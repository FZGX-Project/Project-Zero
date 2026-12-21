# Diagnostics: version, session log, problem reports, crash and hang reports, stalls

What the program records so that a player's report of a problem comes with the data to find its cause.
Player instructions: `tools/package/HOW_TO_PLAY.txt` ("When something goes wrong"). Code: `src/app/diag*.{h,cpp,c}`,
`src/app/session_log.*`, `src/app/problem_report.*`, `src/app/version.*`, `src/app/crash*.{h,cpp}`,
`src/app/stall*.{h,cpp}` and `src/render/stall_marker.h` (the stall catcher, "Stalls" below).

Nothing here changes what the game does: the diagnostics only read the game's state, `--virtual-time` runs stay
byte-identical (cards, last frame, `--audio-out`; checked against a build without them on `title_to_race`), and
`compare_runs.cmake` ignores `save/logs`, `save/reports` and `save/crashes`.

## Version

`src/app/version.cmake` runs at every build (CMake target `fzgx_version`) and writes `version.c` into the build
folder: `"<project version>[-rcN] <commit>[-dirty.<diff hash>] <build date>"`, e.g.
`0.1.9 25507cc-dirty.3bf79f 2026-11-02` (the project version is CMake's `project(... VERSION)`; `-rcN` only in a
release candidate's build, configured with `-DFZGX_VERSION_SUFFIX=-rc1`, which also gives the version information's
text, Properties > Details, the suffix; its numbers stay x.y.z.0).
The commit is git's short hash of HEAD; `-dirty.<hash>` means uncommitted changes (the hash of `git diff HEAD`, so
two different dirty builds can be told apart); without git or outside a repository the commit is `nogit`. The file
is only rewritten when the text changes. `version.h` declares it; the window title ("Project Zero - <version>"),
the log header and the problem reports show it.

## Session log

Every run (also headless) writes `<save>/logs/ProjectZero-<YYYYMMDD-HHMMSS>.log`; the newest 20 are kept
(`kKeepLogs`; older ones are deleted at the start; the `fzgx-<stamp>.log` files of the versions before 0.1.9, when the
program was `fzgx.exe`, count as the oldest). The play folder's log is in `save\logs\` next to
`ProjectZero.exe`. The newest file is the current (or last) session.

**What goes in.** Everything the program writes to standard output and standard error: the application, the
platform layer (`port::log`), the renderer, the audio, the game's `OSReport`, the C runtime and SDL's own messages
(routed to stderr / stdout). There is no separate logging API: print a line (`std::printf`, `std::fprintf(stderr,
...)`, `port::log`, `OSReport`), it reaches the log, and wherever the program's output was sent (a pipe or file of a
tool or test, the console with `--console`). Convention: start a line with its area (`scene:`, `race:`, `card:`,
`render:`, `audio:`, `pad:`, `window:`, `report:`, `fatal:`); errors and warnings go to stderr, with `error:` /
`warning:` in the text.

**How.** `session_log.cpp` redirects file descriptors 1 and 2 (and the Win32 standard handles) into two pipes,
switches `stdout` / `stderr` to unbuffered, and copies what arrives to the original destinations (the pipe or file a
tool or test gave, the console with `--console`, or nothing: they see the same text as without the log) and to the
file. The copying runs in a thread every 4 ms and in the presenter at every frame (`log_set_frame`), so each line gets
the frame it was written in; the file is flushed after every piece (a crash loses at most a few milliseconds).
`log_sync()` copies everything at once (fatal errors, the end, problem reports). Standard output and error are
separate pipes: their order on the console can swap within a few milliseconds (each stream keeps its own order). At
exit (`atexit`) the capture ends and the streams write to their original destination directly again. A stream that
does not write into its descriptor is not captured; the log then says "(the console output could not be captured: only
the program's own events are logged)".

**A window program.** On Windows `ProjectZero.exe` is a window program: no text window opens with it. Started from
Explorer or a shortcut it has no standard handles at all, so `console::setup` (`src/app/console.h`, the first step of
`main`, before anything is printed) gives `stdout` and `stderr` their descriptors 1 and 2 back, writing into NUL, and
this log still keeps every printed line (once it is open: `--help`, a wrong option, `--restore-saves` and
`--import-save` end before it, with no session log). A stream that has a pipe or a file (ctest, `cmake -P`, Python,
Git Bash, a .bat file's redirection, the tools) is never touched. The header line `output: stdout <kind>, stderr <kind>` says where the text
went besides this log: `pipe`, `file`, `console`, `console (attached)`, `console (new)`, `device`, `unknown` (a handle
of another type) or `none` (written into NUL: started without standard handles), with `, repair failed` when a stream
could not get its descriptor back (the log then keeps less). `--console` (development, docs/SETTINGS.md "Command line"):
the messages in a text window - the console of the command prompt the program was started from (attached), else
(Explorer, a shortcut, the Run dialog) a new one (UTF-8, QuickEdit off so that selecting text cannot stop the game).
Ctrl+C, Ctrl+Break and closing that window end the game as closing its window does (the game's own quit: this log is
closed and pending saves are written; closing the text window waits up to about 4 s for that, then Windows ends the
program; a Ctrl+C reaches the game through SDL's own Ctrl+C handling, the same quit); in headless runs (no SDL event
queue) and before SDL is up, Windows' default ends the program at once. `--help` and a wrong option (or value) print
into the pipe or file the output goes to, as before; without one they print into the console of the command prompt the
program was started from (it attaches to it; cmd does not wait for a window program, so its prompt may come back before
the text), and started from Explorer, a shortcut or the Run dialog nobody sees the text (nothing opens, no message box).
The options are read before this log opens: neither has a session log, the exit code is 2. `SDL_Init failed: ...` is a
message box for the player (unattended runs: standard error only).

**Line format.** `HH:MM:SS.mmm  frame | text` for standard output, `... frame ! text` for standard error; the frame is
the number of presented frames (`-` before the first). The first two lines name the version and the start time.

**Header** (`diag::open`, `diag::start`): version, command line, working folder, where the output goes (`output:`,
above); then `--- system ---`: OS version, CPU and logical cores, RAM, GPU (name, type, driver name and version, the
graphics API's version, vendor / device ids), the graphics API in use with its version, GPU and driver strings and
why it runs ("graphics API: Vulkan 1.4.351 on
<GPU name> (<driver version>); the default", OpenGL: GL_VERSION / GL_RENDERER / GL_VENDOR; "the setting",
"--renderer", "the setting, switched from Vulkan in the launcher" (the launcher's Start game on another API), or
"fallback: Vulkan, the setting, could not start; this run only"; docs/SETTINGS.md "Graphics API"; the only
"graphics API:" line of a session - a launcher left with Quit writes "graphics API: Vulkan (the setting)" instead, as no
header follows; the events before it: "fallback: Vulkan could not start (<reason>); OpenGL is tried for this run",
"launcher: the graphics API switches from Vulkan to OpenGL (window ...)", "launcher: OpenGL could not start (<reason>);
back to Vulkan", and in headless and scripted runs "Vulkan could not start: <reason> ..." on standard error before
the program ends with exit code 1),
display (name, resolution, refresh rate, pixel density, scale, number of displays), window size / pixels and its
state (fullscreen, maximized or windowed), video driver, internal scale, virtual time, audio device (rate, channels,
buffer, latency, and where it plays: the system's default device, the chosen device, or the default device instead
of a chosen one that is not connected or does not open), gamepads (name, type), the data folder's marker
(`fzgx-data.txt`: game id, revision, layout),
the save folder with every settings file (`*.ini`, key = value lines shortened) and every folder (file names and
sizes); a background thread checks the data folder against `manifest.txt` (every file present with its size, not
hashed) and prints one `data:` line. `--- session ---` starts the events.

**main.dol's objects** (0.5.0, `src/app/dol_assets.cpp`, right after `--- session ---`, before the game starts): the
application reads the start-up logo (the Nintendo / SEGA screen) and the sound driver's synthesized waves from the
data folder's `sys/main.dol` (found by their console addresses through the DOL header, SHA-1 checked, and the game's
pointers to them checked too) and writes one line: `data: sys/main.dol: the start-up logo and the synthesized sound
waves read`, or `data: sys/main.dol missing or not the supported release (<why>): the start-up logo stays black, the
synthesized waves silent` with `<why>` one of `no sys/main.dol` (missing), `an empty file` (0 bytes: an interrupted
copy), `not a program file (DOL)`, `no section holds the start-up logo` (or `... the synthesized waves`), `the bytes
of the start-up logo differ` (or `... of the synthesized waves ...`), `the game's pointer at 0x801A63D0 does not hold
0x80095EC0` (or `0x801A7348` / `0x80092D40`).
Never fatal: the game goes on with a black logo and silent waves (no sound of the game plays them: docs/AUDIO.md).
In a player's real-time run the logo then stays 40 more retraces after the game's own logo frames (about 0.8 s of
logo in all, as long as on the console: `kBootLogoHoldRetraces` in `src/app/boot_logo_hold.h`, measured), re-presented
at every retrace, so the stall catcher sees pictures and writes no `stall:` line. Headless, scripted, `--frames`,
virtual-time runs and the launcher's test mode hold it 0 retraces, so no test's timeline moves. The development switch
`--boot-logo-hold N` holds it N retraces in any run, and so does an input script's first line `0 !boot-logo-hold=N`
(the line a problem report's `input.txt` starts with; the option wins over it). A line right after says which:
`start-up logo: held N more retraces after the game's own logo frames (<why>)`, with `<why>` one of `a player's
real-time run, as long as on the console`, `a headless run`, `a run with an input script`, `a run with --frames`,
`a run in virtual time`, `the launcher's test mode`, `--boot-logo-hold`, `the input script's !boot-logo-hold` (ctests
`app_dol_assets`: the rule, `app_boot_logo_hold`: the pictures with the option and with the script line).

**Events** (cheap: a few comparisons per frame, no per-frame lines):

| line | from |
|---|---|
| `scene: MD_GAME / SMD_GAME_RACE (was ...)` | the game's mode / submode (`g_game_mode`, `g_game_submode`, the names of its own tables: `_prolog.c` `mode_get_name`, `submode_get_name`); transitional states (-1) are skipped |
| `module: fze.sel.rel loaded` | every menu module load (`modules.c` load observer) |
| `race: start: Grand Prix (kind 1), Ruby Cup race 1, course 1 "Twist Road", Novice class, 3 laps, 1 player(s), 30 machines` + one line per player (machine, place, lap, race timer, speed, energy) | `game_is_race_active()` turning on (`diag_game.c`) |
| `race: state SMD_GAME_RACE (was SMD_GAME_RACE_START)` | game.c's race state (`g_game_race_state`) changing in a race scene: the countdown (also of a race started again by Retry or Settings), the race, the result of a finished race (`SMD_GAME_RACE_RESULT`) or of a failed one (`SMD_GAME_FAIL_RESULT`), `SMD_GAME_OVER`, ... |
| `race: countdown: presented frame 1446 (the input script's numbering), frame counter 1439, seeds game 0xdfd91e41, computer drivers 0xf8f6d43b, effects 0x4a1defba` (0.7.0; the title's demo race after boot_to_title.txt's input) | right after the line of each countdown's race state `SMD_GAME_RACE_START` (also of a race started again, and of the title's demo races): where the countdown met the input and the game's state then, to replay a drive a player recorded (a problem report's `input.txt`, below) exactly. *presented frame*: the frame number of an input script's lines and of `input.txt` - it counts from the session's start, the start-up logo's held retraces included (`0 !boot-logo-hold=N`); *frame counter*: the game's `g_frame_counter`; *seeds*: the game's random seed (`g_rand_seed`), the computer drivers' (`enemy_ctrl.c`) and the effects' (`effect.c`). The game seeds its random numbers from the clock, which runs during the held retraces too, so a replay meets the game in the same state only with the same hold: the same frame counter and seeds on this line show it did (ctest `scenario_countdown_line`: the line, and the presented frame 40 more with the logo held 40 retraces at the same frame counter). Diagnostics only: nothing of the game changes |
| `race: balance slider: P1 50` (0.8.0; `, P2 30` ... with more players) | right after each countdown line of a race with players: each player's balance slider of the machine settings (0..100, 50 the middle; game.c `game_get_racer_slider`: what the race's machines were made with), so a recorded drive's test can set it (`!balance=N`, tools/scenario/report_drive.py). Diagnostics only |
| `race: P1 finished: Blue Falcon (machine 6), place 3 of 30, finish time 2'01"345 (laps 0'40"512 0'40"409 0'40"424, best lap 2; N frames after the start)` (+ ` (replay)` in a replay) | a player's machine completing the laps (the machine noted at the start or the countdown: at the goal game.c hands it to the computer, so `Car.player` is -1 from then on; `CAR_FLAG_FINISHED` marks the goal). The finish time is the time the game shows for it (0.5.0): `CarCourse.total_time`, the lap times as shown (each cut to whole milliseconds) added up - the TIME screen's TOTAL, the story's CLEAR TIME, the results table, the ranking and the record. The laps are listed in the TIME screen's order (lap 1 first; the game keeps the last 8: `last 8 laps` in longer races), the best lap by its number. The race timer the HUD counts up is 0-16 ms more (it already holds the next lap's part of the crossing frame) |
| `race: P1 out of the race: Blue Falcon (machine 6), lap 2, no finish time (race timer 1'02"345; N frames after the start)` | a player's machine retired or destroyed (`CAR_FLAG_OUT_OF_RACE`) before the goal (the results table says DISQUALIFIED) (+ ` (replay)` in a replay) |
| `race: P1 did not finish: Blue Falcon (machine 6), lap 1 of 3, no finish time (race timer 0'12"345; the race was left N frames after the start)` | a player's machine that raced (race state `SMD_GAME_RACE`) but neither finished nor went out when the race was left: Retry, Settings (written at the next countdown), Select Course, Quit, the end of the race scene; lap and race timer as last seen racing (+ ` (replay)` in a replay). Not for the title's attract race and demos |
| `race: end (N frames after its start)` | the race scene ends |
| `card: write slot A f_zero.dat (12 times), 98304 bytes: READY (0)` | every CARD operation (mount, unmount, check, format, open, create, read, write, delete, rename) with its final result code (`card::set_op_observer`; equal consecutive operations make one line, written when another comes or after half a second) |
| `card: ...` (recovery, backups, damaged saves) | the card layer's own messages (`card.cpp`, `backup.cpp`, `notice.cpp`) |
| `card: card_a: 8P-GFZE-f_zero.dat.gci (it is a save of a GameCube or Dolphin, which the game cannot read as it is: import it with "Import .gci files..." on the launcher's Saves page) was moved aside as 8P-GFZE-f_zero.dat.gci.bad: the game does not see it` (0.10.0; or `... could not be used (...): restored its backup ...`) | a console save copied straight into a card folder (docs/INPUT_AND_SAVES.md "Importing GameCube / Dolphin saves"); also in `backups/recovery.log`, with the message box `[saves] Project Zero - GameCube / Dolphin save` |
| `Sofdec: movie ... started / ended / stopped at frame N of M` | `src/port/cri/mwsfd.cpp` |
| `render: EFB copy read back to memory: 320x224 I8 from 960x672, the whole picture, picture N, 2.4 ms` (0.6.0) | a race capture read back from the GPU into the game's capture buffer (`GXPortCopyToMemory`, `src/render/gx/gx_texture.cpp`; "Race captures" below): one line per capture, 1 to 300 frames after player 1's own finish of a cup race and after the reporter's comment on the answer in the winner's interview; the copy's size at the internal resolution it is reduced from, `picture N` the renderer's count of display copies (not the presented frame number), the time it took. Of a picture widened for an ultrawide screen: `..., the middle 1/1.31 (the 16:9 view of a picture shown at 2.33:1), ...` (the photo is its middle 16:9 part). A read-back that fails says so on standard error and leaves the memory as it was |
| `pad: controller ports: 1 keyboard + gamepad auto; 2 gamepad auto; ...`, `pad: gamepad connected / disconnected ...`, `pad: controller N <- gamepad ...` | `src/port/pad/pad.cpp`: the port settings when PADInit reads `input.ini`, connections, every change of the port assignment |
| `menu: setting changed: settings.ini [game] when_not_in_front: keep_running -> pause` (0.9.1) | the in-game menu when it closes (Back to the game, Quit or Restart now): one line for every setting of `settings.ini`, `input.ini` and `memcard.ini` whose value differs from the one it had when the menu opened (`<file> [section] key: old -> new`, `""` for an empty value; `memcard.ini` has no sections). It is the change of that visit: a setting changed and changed back in the same visit gives no line. At most 16 lines per file, then `<file>: N more settings changed (not listed)`. The program's own note `wide_screen_request` is left out. Only the in-game menu writes these lines: the launcher and the hotkeys (F10, F11) do not (`src/app/ui/settings_ui.cpp` `log_changes`) |
| `menu: restart: the program starts again when this one has ended` (0.9.1) | **Restart now** in the in-game menu, after its `setting changed` lines and before `menu: closed (restart)`. The line `menu: the program starts again` that follows when the program has ended (just before the new one is started) comes after the session log has closed, so it is only in the program's output |
| `window: resized to WxH`, `fullscreen`, `windowed`, `focus lost / gained`, `minimized`, `restored`, ... | SDL window events (`diag::event`; resizes once the size settled) |
| `display: added / removed / mode changed`, `audio: playback device added / removed` | SDL device events |
| `audio: output device now Speakers (Example Audio) (the default device: the chosen "External DAC" is not connected)` (0.9.1) | where the sound plays after every move of the stream: a choice in the menu (`(the chosen device)`, `(the system's default device)`), a chosen device unplugged or connected again (`(the chosen device, connected now)`), at the start when the chosen device is not there or does not open; `audio: output device now none (no sound: the chosen "External DAC" is gone and no other device opens)` when not even the default device opens (`src/port/audio/output.cpp`; docs/AUDIO.md "The sound card") |
| `audio: the chosen output device "External DAC" could not be opened (<SDL's reason>); tried again in 2 s` (0.9.1) | a chosen device that is connected but does not open: the default device plays (`... (the default device: the chosen "External DAC" could not be opened)`); the fourth failure in a row ends with `; tried again when a device is connected`. `audio: the default output device could not be opened (<SDL's reason>)`: the chosen device is gone and the default does not open either (no sound until the next device event) |
| `audio: the default device is now Headphones (...): the sound plays there` (0.9.1) | once a second at most: the stream on the system's default device moved with it (Windows' default changed, or the default was unplugged: SDL moves such a stream itself, so only the device's name shows it) |
| `slow frame: 83.4 ms (game and renderer 80.1 ms, waiting 3.3 ms): N draws, ..., N pipelines created (X ms); scene ...` | a present more than 50 ms after the previous one, at most one line per 2 s (the rest are counted in the next line); renderer stage times too when `--perf` is on; not in virtual time. Time the game was paused on purpose since the previous present (the in-game menu, the window not in front with **Pause**, a message box) is not the frame's: it is left out (0.9.1), the line then says `(and N ms of a deliberate wait left out)` after the scene, and a frame that is slow only by such a wait gets no line (and is not counted in the next line's "more") |
| `frame rate: the game ran at 27.5 game frames a second for 5.8 s (frames 1390-1552, scene MD_SEL / SMD_SEL_MACHINE): slower than the console's 59.94 - its frames took longer to make than a display retrace (game and renderer 33.1 ms a frame, waiting 3.2 ms, the longest frame 75 ms)` (0.9.1) | a stretch of 2 s or more in which the game made fewer than 57 game frames a second while it was working: real-time runs with a window only (not headless, not in virtual time), fixed 60 and unlocked alike (it counts game frames, not pictures). The time is judged in parts of at least 1 s: a part is slow when it had under 57 game frames a second AND the game was idle (waiting for the display) less than half of it - the scenes in which the game itself waits for the display between frames (the machine settings, the course intro, "START YOUR ENGINE", near 40-50 game frames a second on every PC) give no line. A time between two game frames over 150 ms (a loading pause or a freeze: the `stall:` lines say those), a deliberate wait (the in-game menu, the window not in front with **Pause**, a message box) and a minimized window are left out and end the stretch; a scene change does not end it (`scene A, then B`). The line comes when the stretch has ended (about a second later), at most one every 5 s: a stretch that ends sooner gets its line when the 5 s are over, and when more end meanwhile the latest gets it with `(and N more such stretches since the last line, the slowest X game frames a second)`; one still running when the program ends gets its line then. `game and renderer` / `waiting`: the time per game frame the game worked / waited for the display; with `--perf` also `; renderer stages: ... gpu X ms a frame`. It gives no advice: it says that this PC made the game slower than the console there (`src/app/diag.cpp` `check_frame_rate`, `src/app/diag_util.h` `FrameRateWatch`) |
| `audio: N underruns (gaps in the sound) and N dropped blocks in the last second` | `port::audio::output_info()` once per second |
| `render: warning: N unknown display list commands`, `render: error: the GPU device was lost ...`, `render: pipeline creation failed`, `vkQueueSubmit failed`, `vkAcquireNextImageKHR failed`, `vkQueuePresentKHR failed` | the renderer (once each for the per-frame ones) |
| `report: ...` | problem reports (below) |
| `fatal: <message> at frame N; the state:` + the state summary | the crash / hang report's writer (below): `fatal: PANIC ...` (OSPanic), `fatal: not decompiled yet: ...`, `fatal: the program aborts (SIGABRT)`, `fatal: std::terminate: ...`, `fatal: crash: EXCEPTION_ACCESS_VIOLATION ...`, `fatal: hang: no new picture for 10.0 s ...`; before it the report's first lines (`crash: ...` / `fatal: ...` / `hang: ...`, `crash report: writing <folder>`, the minidump) and the stack; the session's last line is `crash report: saved <folder> (...); the program ends (exit code X)` |
| `watchdog: a hang report after 10 s without a new picture (30 s before the first one)` | `crash::start` (or `watchdog: off`) |
| `stall catcher: looks at the game thread when no game picture came for 150 ms and 300 ms, ...` (or `stall catcher: off (...)`) | `stall::start` ("Stalls" below) |
| `stall: 312 ms without a game picture (after frame N, scene ...): the game thread is in vk fence wait ... for 290 ms; its CPU time 4 ms of 312 (it waits) \| stack: ... \| page faults +12 \| system CPU 63 % \| other programs: ... \| the next picture came after 354 ms` | the stall catcher: a game picture 150 / 300 ms late in a real-time session with a window: a full look, a short line (`... \| short line (...)`), a line `... over before the catcher looked ...` (a stall that ended before a look, written at the next picture) or, for the game's own loading pauses, a compact `stall: N ms without a game picture (..., loading): the game's own pause ...` ("Stalls" below); since 0.9.1 a deliberate wait during a stall (the in-game menu opened in it, the window not in front with **Pause**, a message box) is left out of its times and said at its end |
| `graphics: Vulkan started in 520 ms (the window 40 ms, the renderer 480 ms)` (0.9.1) | every start of the game's window and its renderer (`src/app/main.cpp` `open_graphics`: the first start, in whose window the launcher runs too, a start after the fallback to the other graphics API, the launcher's switch of the graphics API and the way back after a switch that failed); `OpenGL` for the OpenGL backend. Not in headless runs (no window). It is not the header's `graphics API:` line (there is still only one of those) |
| `render: OpenGL started in 6702 ms: contexts 380 ms, 8 shaders and 9 programs 6150 ms, the rest 172 ms` (0.9.1) | the OpenGL backend's start (`src/render/gl/gl_device.cpp` `GlBackend::init`; also headless and on the plain 4.1 path): the contexts made and checked, the driver compiling the shaders and linking the programs (on some drivers this takes seconds the first time, before its own shader cache has them), and the rest (buffers, the EFB, the presenter thread). `tools/perf/longplay.py` counts it as an informational renderer line (it does not fail a long play) |
| `render: swapchain made (for the window): 1280x720, 3 images BGRA8, vsync (FIFO), 521.1 ms`, `render: swapchain rebuilt (<reason>): WxH -> WxH, ...` | every Vulkan swapchain with its reason, its images' colour format (0.4.0) and cost ("Stalls" below) |
| `pipelines: 24 pre-built in 3.1 ms on a worker thread (7 for clears, 17 from the list, 0 learned)`, `pipelines: 0x0c2c4 was in no list: made on the game thread in 0.4 ms (added to vulkan_pipelines.txt)` | the Vulkan backend's pipeline worker (docs/RENDERER.md "Pipelines"): once, when it has made the EFB clear pipelines and the listed pipelines at start; a pipeline that no list had, made while the game drew (each key once; the next start makes it beforehand). The worker starts as soon as the Vulkan device exists, and the launcher already runs in the game's window with its renderer, so a launcher left with **Quit** has made them too: its log has the `pipelines: N pre-built ...` line after `launcher: quit` (and the `graphics API:` line, above); a driver that keeps compiled shaders on disk has them for the next start |

**The save import** (`ProjectZero --import-save F ...`, 0.10.0, experimental) starts no session log: it writes to the
program's standard output (the console with `--console`). Its lines: the boxes' texts as `[saves] Project Zero -
import saves (experimental)` with the text and `[saves] -> <button>`; one line per file, `import: <file>: imported as
<host file> (added|replaced|already there)`, `import: <file>: refused: <reason>` or `import: <file>: not imported
(cancelled)`; the card layer's `card: card_a: a new card for an import (card.ini with a new serial number)` and
`card: card_a: imported <host file> (a GameCube / Dolphin save, chosen by the player)`. The "imported" line also goes
to `backups/recovery.log` with the date and time. In an unattended run it prints `--import-save asks the player; it
cannot run --headless` (or `... in a window that is never shown`) on standard error and ends with exit code 2.

## Problem reports (F12)

**Only with `--problem-reports`** (1.0.1): without it, the default, the program keeps none of the buffers below in
memory (no small pictures are asked of the renderer, no sound and no input is kept: `report::set_enabled`,
problem_report.h), F12 and `!report` make no report (the log says `report: problem report asked for (F12), but
problem reports are off: start the game with --problem-reports to make them`), and crash and hang reports have no
`frames/`, `audio.wav` and `input.txt` (everything else in them stays). Before 1.0.1 the buffers were always kept,
in memory only (nothing of them was written until a report). Tests: `scenario_problem_report_off`,
`scenario_crash_report_no_buffers`.

With it, F12 (F11 is fullscreen; both keys can be changed on the launcher's Hotkeys page, docs/SETTINGS.md) or the input script
command `!report` (tests) writes
`<save>/reports/report-<YYYYMMDD-HHMMSS>/` at the next present; the newest 20 are kept (`kKeepReports`). The
confirmation does not stop the game: a small square in the top right corner of the picture in the window
(`render::set_indicator`, drawn onto the swapchain image only, so frame dumps and readbacks never show it) is amber
while the report is written and green for 6 s after, visible in fullscreen too; the window title says
`saving a problem report...` and then `problem report saved: report-...`; the log gets
`report: problem report asked for ...` and `report: saved ...`. (The square and the title are only checked by
reading the code: test runs are headless.)

| file | content |
|---|---|
| `screenshot.png` | the picture on the screen as the window shows it (the display copy at the internal resolution, widened to 16:9 in the game's wide screen mode like frame dumps) |
| `frames/frame_NNNNNNN.png` | the last 30 s at 2 pictures per second (288x216, 384x216 at 16:9), named by frame |
| `audio.wav` | the last 30 s of the mixed sound (48 kHz stereo) |
| `input.txt` | the controllers' input of the last 2 minutes (`--input-history-minutes N`: the last N minutes, 1..60, so a whole race a player recorded can be played again) as an input script (one line per change, `src/app/input_script.h`; since 0.8.0 with the analog L / R triggers' travel as `trig L R` words where it is not what the buttons say, so a half-pressed gamepad trigger plays back too; the trig and stick values are the controller's before the origin the game took at its controller reset, PADReset, and a replay starts from origin 0, so a gamepad whose trigger or stick rests away from 0 plays back only approximately): `ProjectZero --input input.txt` plays it again; frames count from the session's start, so it reproduces a whole session only if it was shorter than 2 minutes, and only approximately in real time (development commands such as `!unlock-all` are not recorded). Its first line `0 !boot-logo-hold=N` holds the start-up logo as long as the session did (40 retraces in a player's real-time run; the held retraces count as frames), so the input meets the game at the same frames although a scripted run holds 0 otherwise |
| `state.txt` | version, when, frame; the scene, the race (mode, cup, course, class, laps, players, each player's machine with place, lap, race timer, speed and energy), the last 16 scene changes; the graphics API in use (as the log's header), renderer counters, the audio device (and, 0.9.1, where it plays: `; output device: the system's default device`, `the chosen device` or `the default device: the chosen "X" is not connected`), the controllers' last input, the gamepads (how they are read, DirectInput, the input thread's last update - `NO UPDATE FOR N ms so far` while the controls stand still - and its counts; docs/INPUT_AND_SAVES.md "Threads / SDL"); the session's last 5 `stall:` lines and the count of loading pauses |
| `session.log` | the session log so far |
| `settings/` | the settings files (`*.ini`) |
| `save/` | the memory card folders and the save backups |

**A recorded drive as a test** (0.8.0): with `--problem-reports --input-history-minutes 10` (start ProjectZero with them) `input.txt`
holds a whole race, and the session log names each race's countdown with the frame it met the input
(`race: countdown: presented frame P (the input script's numbering), frame counter F, seeds game G, computer drivers
C, effects E`). `tools/scenario/report_drive.py` turns a report into a test: `info REPORT` lists the races (start,
countdown, outcome, whether input.txt holds them); `make REPORT --template T --out SCRIPT --race-input FILE` copies the
template's menu lines up to its marker `#@drive E`, which becomes `E !wait-countdown` plus the player's input from the
countdown to the finish at the same distances (later template lines `F+N` / `C+N` count from the expected finish /
cut; more markers `#@drive F+N` play the drive again, e.g. after Retry), and writes the race input (`--race-input`,
src/app/parity.cpp) that pins the game's and the computer drivers' seeds until race frame 0 and sets the effects'
seed and the frame counter there (race frame 0 is the game frame after the countdown line: its seeds, its frame
counter + 1); `check REPORT OUT` compares a replay's finish line with the report's. Only the run's first countdown is
pinned; the test chooses the same machine and settings as the player. The rivals' start:
between the race input's last pin and the countdown line the computer drivers draw their start delays and course
marks (n draws, the same for every difficulty: story chapter 2 1, 3 66, 4 48, 6 6, 7 87, 8 2, the others and a
time attack 0), so the race input pins the seed n draws before the line's (the generator can be inverted) and
sets the line's at race frame 0, and the test expects the line's computer-drivers seed (`make --enemy-draws N`
for other races; when it differs, `check` fails and names the right n). A story mission is judged by its result state
(MISSION CLEAR / FAILED) as well as its finish line: a failed mission can cross the goal. Since 0.8.0 a report
also keeps the analog L / R triggers' travel (`trig L R` in `input.txt`) and the balance slider (the session
log's `race: balance slider:` line; a template line `#@balance F` becomes `F !balance=V`, F after the boot's game
data step and before the menus leave the machine settings: docs/SETTINGS.md); `info` and `check` say
when a report of an older build lacks them (checked with a drive whose analog R trigger was half-pressed near its
end - 1'30"886 instead of 1'29"993 - and one with the slider at 45: both replayed to the millisecond; the same
scripts without the `trig` words, or with the slider at 50, did not). Every menu line of the template before
`#@drive E` must apply before the countdown begins: the `!wait-countdown` starts checking when the line before it
applied, and a countdown already on then counts only after it went off and on again. Checked in 0.8.0 with a drive of the
development pilot recorded in a run with `!report`: replayed through other menus (60 frames later, and through the
shop and the staff ghost's menus), the finish time was the recorded one to the millisecond, also for a second replay
after Retry with free seeds. `tools/scenario/staff_ghost_beaten_template.txt` is the template of the staff ghost
beaten test (docs/STATUS.md SG-03); `report_drive_selftest` (quick) checks the tool on a made-up report.

**How.** The presenter keeps the buffers: a small picture every 30 frames (`render::request_thumbnail`: the GPU
scales the presented display copy and copies it to a host buffer of the frame; `take_thumbnail` collects it a few
frames later without waiting), the audio capture sink fills a 30 s ring, and `pad::last_input()` (what each port
delivered at the last `PADRead`, before the analog mode and clamping) feeds `InputHistory` (changes only). A report
copies the buffers, reads the screen (`render::read_last_frame_rgba`, one GPU wait), copies the settings and card
folders (after `storage::wait_pending()`), and a worker thread writes the PNGs, the WAV and the texts (about 1 s,
the game runs on; another request meanwhile is ignored and logged). The program's end waits for the worker.

**Memory**: pictures 60 x 384x216x3 at most (about 15 MB), sound 5.5 MB, input history a few hundred KB: about
21 MB. A report is 10-20 MB on disk (the PNGs are compressed with fixed Huffman codes only).

## Cost

Per frame: a look into two empty pipes, a few comparisons of game globals, the input of 4 ports, the audio copy;
every 30 frames a 384x216 GPU blit and copy. Measured with timers around `diag::frame` and the audio sink (2026-10-27,
on the test PC): about 20 us per frame for the frame work and 2 us for the sound, i.e. 0.13 % of a 60 Hz frame (the
headless race of `title_to_race` costs about 2.5 ms of CPU per frame; `--perf-csv` runs with and without the
diagnostics differ by less than the run-to-run noise). A report itself: one GPU readback of the screen in the
presenter (a few ms) and copying the card folders; the rest runs in the worker thread.

Memory while the window is minimized (0.8.1, docs/PROBLEMS.md P-850): a minimized window presents no picture (Vulkan
has no swapchain for a window without a size, OpenGL skips the swap), and the graphics driver keeps the GPU times of
every frame's work until the next present, so the program's memory grows by a few MB per hour while the game runs
minimized (measured: about 2 MB on Vulkan and 4.5 MB on OpenGL in 41 minutes); the first pictures after the restore
commit a little more (about 2 MB), and part of it comes back later (net about +4 MB after 41 minutes minimized).
Accepted as it is: pausing the game while minimized by default would change what it does, and the amount is small.
A player who wants the game to stop while minimized chooses Pause in the setting "When the game window is not in
front" (docs/SETTINGS.md; the default, Keep running, is the behaviour measured here).

## Tests

- `test_diag` (tests/app): names and rotation, line prefixes, input history to script, WAV header, widening, and a
  real session log in a scratch folder (capture of both streams, frame numbers, lines written in pieces, 20 kept,
  copy, the console after the end); 0.9.1: the session log's `setting changed` lines (the differences of two settings
  texts: the file's order, keys only in the old text, empty values, the 16-line limit), the header's window state, and
  the frame-rate stretches (`FrameRateWatch`: the console's speed and the game's own slow scenes give none, a stretch
  under 2 s none, a deliberate wait, a minimized window or a time over 150 ms ends one, one line per 5 s with the
  others counted, the line at the program's end).
- `scenario_problem_report` (tests/scenarios/problem_report.txt, `run_scenario.cmake -DEXPECT_REPORT=ON`): the race
  of practice_lateral_shift, `!report` at frame 5300; checks every file of the report (at least 55 pictures, 30 s of
  sound, the input script containing the scenario's own line `5200 A stick 40 0`, the state summary of the race) and
  the log line `report: saved`.
- `scenario_fatal_log` (tests/scenarios/fatal_log.txt, `check_fatal_log.cmake`): the input script command `!panic`
  (an OSPanic, `diag.cpp`) at the memory card screen; the program must end with exit code 3, its session log must hold
  the panic line and the state (scene, the last scene changes) with the frame it happened in and end with the crash
  report's line, and the crash report's `crash.txt` must name the panic, the place that called OSPanic (`where:`) and
  OSPanic on the stack.
- `stall_capture`, `app_stall_catcher` and `app_stall_catcher_race` (full tier only): the stall catcher ("Stalls"
  below, "Tests"); `app_diag_lines` (quick, 0.9.1): the frame-rate line and the deliberate waits left out of the
  loading and slow-frame lines (there too).
- `crash_helpers` (tests/app/test_crash.cpp): exception / signal names, address formatting, demangling and, on this
  test program itself, the PE symbol table, address descriptions (own functions, C++ names, kernel32 through
  dbghelp), the build id and a stack walk from a captured register state; on Linux the program's ELF build id, on macOS its Mach-O
  UUID.
- `scenario_crash_report` / `scenario_hang_report` (tests/scenarios/crash_report.txt, hang_report.txt,
  `check_crash_report.cmake`): `!crash` / `!hang` at frame 600 (memory card screen), headless. The program must end
  with a non-zero exit code (124 for the hang, after the watchdog's 10 s: about 20 s in all) and without a message box
  (a box would wait for a click: the test would time out); the report must hold `crash.txt` / `hang.txt` with
  `fzgx_dev_crash` / `fzgx_dev_hang` on the faulting / hung thread's stack (for the crash also `what:
  EXCEPTION_ACCESS_VIOLATION ... writing address 0` and `where: ProjectZero.exe+0x... fzgx_dev_crash+0x...`), the minidump
  (1-100 MB), state.txt (the memory card scene), input.txt (the script's own lines), audio.wav, at least 5 pictures and
  session.log; the session log and its copy must end with the report's final line. With the toolchain next to the
  compiler (found by `tests/CMakeLists.txt`): `llvm-symbolizer --relative-address` must turn the report's first
  program offset into the function and its line in crash.cpp, and `lldb -c ProjectZero.dmp ProjectZero.exe -o "bt 8"` must show the
  function at its line in crash.cpp.
- `scenario_fatal_log_hidden`, `scenario_crash_report_hidden`, `scenario_hang_report_hidden` (0.8.1; `HIDDEN=ON` in
  the same check scripts): the same three sessions in a window that is never shown (`FZGX_HIDDEN_WINDOW=1`,
  `--no-launcher`, `--null-audio`, a 640x480 window from settings.ini) instead of `--headless`, as long play runs:
  the same report, exit code and final log line, and the session log's line `unattended: the window is never shown
  (FZGX_HIDDEN_WINDOW)`. The check script stops a run that has not ended after 150 s (a message box would wait there)
  and fails.
- The window program (0.9.0, tests/cmake/v090_window.cmake; quick tier unless noted): `app_log_without_console`,
  `app_launcher_without_console` and `reports_without_console` (full tier, needs `FZGX_DATA`) start the program as
  Explorer does (`tests/app/start_detached.c`: no standard handles, a job object, for the runs without graphics a
  desktop nobody sees): the session log (with `output: stdout none, stderr none`), the launcher's log lines and a
  problem report still have the printed lines. `app_console_switch_pipes` (`--console` with pipes changes nothing),
  `app_help_pipe` (the usage text through a pipe), `app_unattended_crt_errors` (the C-runtime line in stdout and the
  session log), `app_bad_option_detached` (a wrong option without standard handles: exit code 2 within 15 s, nothing
  waits for a click; also with `--headless` after it), `app_window_subsystem` (the program is a window program),
  `app_version_resource` (the version information of the program file) and `scenario_output_sentinel_selftest`
  (`run_scenario.cmake` fails a run whose standard output has no `command line:` line: "the program's output did not
  reach the test"). Tried by hand with the 0.9.0 program instead (they need a visible text window; Windows 11 with
  Windows Terminal as the default terminal): in cmd `start /wait ProjectZero.exe --console` shows the messages in
  that window (`output: stdout console (attached), stderr console (attached)`); Ctrl+C there and closing that window
  each end the game normally (the session log's last lines as after Quit; closing Windows Terminal's window was
  logged as the game window's close request, not with the line `console: the console was closed`);
  `--no-such-option` there prints its message and the list of options, and no window opens; from the Run dialog
  (Win+R) `ProjectZero.exe --console` opens a new text window (`console (new)`), and closing it ends the game
  normally (`console: the console was closed`); "Restore a save backup.bat" shows the `[saves]` lines in its own
  window. Not tried: PowerShell 7, and a desktop shortcut with `--console`.

## Race captures (0.6.0)

The Master-class staff roll shows six photos: one of each race of the cup, taken within 5 s of player 1's finish
(from a random moment of the first 2.5 s on, as soon as the machine is a good size on the screen; Ruby cup race 1 of
`capture_store.txt`: 65 frames after the finish), and one of the winner's interview, taken after the reporter's
comment on the answer (game.c `game_capture_start` / `game_event_capture_store`, interview.c). Each is a half-size
copy of the picture before the HUD, 320 x 224 grey texels (`GX_TF_I8`); `game_event_capture_store` reads it back
from the GPU (`GXPortCopyToMemory`, docs/RENDERER.md "Copies read by the CPU") and sends it to ARAM, slot after slot
from 0xF24000 (71680 bytes each); the ending movie's CAP01..CAP06 screens draw slots 0..5, each only when it is below
the count of captures (movie.c), which game.c `game_init` sets back to 0 when a cup or another race mode begins (the
races of a cup run within it, so the count grows over the cup). After the AX cup's six races the six slots hold race
photos, and the interview's capture goes to slot 6: the count is clamped to 6 only after the DMA, so its 71680 bytes
land at 0xF8D000, 0x8800 of them over the font's ARAM from 0xF96000 (font.c; read only at start-up, so nothing
shows). That is the original's code path; before 0.6.0 those bytes were zeros, now they are the interview photo.
Development aids (none of them changes the game):

- the session log's line `render: EFB copy read back to memory: ...` (Events above) for every read-back;
- `FZGX_CAPTURE_DUMP=<folder>`: each read-back also as a PNG in that folder (made when it is not there),
  `copy_readback_001.png`, `002`, ... in the session's order (the bytes written, decoded, opaque);
- input script commands (`src/app/dev_commands.c`):
  - `!captures` / `!captures=LABEL`: one line `captures[ LABEL]: count N`, then per slot below the count `capture[
    LABEL] S: mean M, std dev D, sha256 H, picture capture[_LABEL]_S.png`: the mean and standard deviation of its
    texels (0..255) and the SHA-256 of its 71680 bytes as ARAM holds them (read through the AR port's host buffer,
    `ARGetHostBuffer`; Python's `hashlib.sha256` of the same bytes gives the same digest), and the slot as a grey
    picture (untiled) in the `--dump` folder (else the save folder; `picture -` when it could not be written). A slot
    that was never written holds leftover memory: noise, or a flat picture;
  - `!wait-capture`: waits until the count grows (the game stored a capture; also counted from a smaller count after a
    race start set it back), `!wait-capture=N`: until the count is N or more (`src/app/input_script.h` "!wait-EVENT");
  - `!staff-roll` (tests only): the staff roll of the Master-class ending from its staff names on (the movie mode with
    the ending's script without the champion's picture and movie, interview.c `interview_start_ending_movie`), so
    that a short scenario shows its CAP screens without winning a Master-class cup first; the mode changes at the
    end of the frame.
- Tests (full tier; `tests/cmake/v060_game.cmake`, `tests/scenarios/check_captures.cmake` and `check_captures.py`):
  `scenario_capture_store` (+ `_gl`, `_ultrawide`: the photo of a Grand Prix race is the race picture of the copy's
  frame, of a widened picture its middle 16:9 part), `scenario_capture_staff_roll` (the staff roll's CAP01 shows it)
  and `scenario_gp_ending_captures` (labels `long` and `full`: a Master-class cup won, six photos, each on its CAP
  screen). Each also checks that every ARAM slot holds exactly what its read-back wrote (the FZGX_CAPTURE_DUMP
  pictures), with thresholds set from the first runs (the values measured are written next to them in
  check_captures.py: a photo's standard deviation 26-56 and smoothness 0.93-0.99; a slot of zeros has a standard
  deviation of 0, leftover memory a smoothness of 0.1).
  A development tool that is not published compares a capture with the original's.

## Crash and hang reports

When the program crashes, stops on a fatal error or hangs, it writes `<save>/reports/crash-<YYYYMMDD-HHMMSS>/`
(`hang-<...>/` for a hang; the newest 20 of each kind are kept, `crash::kKeepCrashReports`), ends the session log with
a final line, shows a short message box (never in an unattended run, below; Windows: "Open the folder now?" Yes / No)
and ends.

**Unattended runs.** Nobody can click a message box in a run with `--headless` or in a window that is never shown
(`FZGX_HIDDEN_WINDOW` set, or the launcher's test mode `FZGX_LAUNCHER_TEST`: tests, and long play, which runs its
sessions so, `tools/perf/longplay.py --window hidden`). `main.cpp` decides this once at the start
(`Options::unattended`) and passes it down: such a run writes the same report and ends with the same exit code without
the box, the system's own error windows are off (Windows: `SetErrorMode` without the fault dialog,
`_set_abort_behavior` without the abort message and the fault report), the start-up errors (a processor without FMA3,
no game data, a disc image that cannot be used, the graphics) go to standard error only, it never asks for the disc
image, the damaged-save messages go to the log with their default answer, and `--restore-saves` and
`--import-save` (which ask the player) refuse to run. A hidden window's session log says so in its first lines:
`unattended: the window is never shown (FZGX_HIDDEN_WINDOW)` (or `(FZGX_LAUNCHER_TEST)`). Every unattended run (also `--headless`) has the line
`unattended: the C runtime's error messages (a failed assert() and the like) go to standard error, not into a message
box` in its first lines (`_set_error_mode(_OUT_TO_STDERR)`: a window program's C runtime would show them in a message
box). A player's run (a window that is shown) still gets the box.
Long play also stops a session still running at its wall-clock limit (`--timeout-minutes`); before that it keeps the
process's state in the session's folder: a minidump (`timeout.dmp`, Windows, the contents of the crash handler's) and
the stacks of all its threads that lldb reads from it (`timeout_stacks.txt`; `timeout.txt` says what was written).
Code: `src/app/crash.{h,cpp}` (handlers, report writer, watchdog, development commands), `src/app/crash_util.{h,cpp}`
(symbol table, stack walks, names). Player text: HOW_TO_PLAY.txt "When something goes wrong".

| what | caught by | exit code |
|---|---|---|
| an exception nobody handles: access violation, stack overflow, illegal instruction, division by zero, ...; on Windows also an uncaught C++ exception (it reaches the filter from `RaiseException`, code 0x20474343, before `std::terminate` would) | Windows: `SetUnhandledExceptionFilter` (set at `diag::open` and again at `diag::start`, after SDL, Vulkan and the driver are loaded); Linux / macOS: `sigaction` for SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP with `SA_ONSTACK` (an alternate stack for the main thread) | the exception code (0xC0000005, ...); POSIX: 128 + signal |
| OSPanic | `port::set_fatal_hook` -> `diag::fatal` -> `crash::fatal` | 3 |
| abort (assertions, the C++ runtime's `abort_message`, ...) | SIGABRT handler | 3 |
| `std::terminate` (uncaught exception on Linux / macOS, `noexcept` violated, a joinable `std::thread` destroyed) | `std::set_terminate`; the exception's `what()` goes into the report | 3 |
| an invalid parameter to a C runtime function (Windows) | `_set_invalid_parameter_handler` | 3 |
| a hang (below) | the watchdog thread | 124 |

| file | content |
|---|---|
| `crash.txt` / `hang.txt` | version, report name, time, presented frame, session log; `what:` (the exception with its parameters, e.g. `EXCEPTION_ACCESS_VIOLATION (0xC0000005): writing address 0x0000000000000000`; the fatal error's message; the hang's time without pictures); `where:` the faulting address as `module+offset  function+offset` (for a fatal error or a thrown exception the first program frame outside the error's own path: handler, OSPanic, `abort`, `__cxa_throw`, ...; for a fault inside a library also `called from:` the first program frame); `thread:` id and role (`the main thread`, `presented the last picture`); the stack (`#N module+offset  function+offset`, up to 64 frames; the functions from the program's own symbol table, other modules through dbghelp: PDB files or `(nearest export)`), the registers; for a hang the stacks of all threads (the one that presented the last picture first, with thread names); the program's path and build id, the symbols file, a ready `llvm-symbolizer` command with the program's offsets and the `lldb` command for the minidump |
| `ProjectZero.dmp` | Windows minidump (`MiniDumpWriteDump`): every thread with its stack and registers, the program's own globals (the data segments of ProjectZero.exe only: those of the system's and the driver's libraries would make it several times larger), memory around the pointers on the stacks, thread and module information; 5-7 MB. A fatal error or a hang has no exception of its own: the dump gets one with code 0xE046544C ("FTL") / 0xE0484E47 ("HNG") and the registers captured where the error was found / of the hung thread, so debuggers select that thread. Linux / macOS: none (a core dump has the same: `ulimit -c unlimited`) |
| `state.txt` | the problem reports' state summary (scene, race, players, the last scene changes, the graphics API in use, renderer, audio, controllers, the gamepads' line, the last 5 stall lines) |
| `frames/`, `audio.wav`, `input.txt` | the problem reports' buffers: the last 30 s of small pictures and of sound, the last 2 minutes of input as an input script (no screenshot: reading the GPU in a broken program could hang) |
| `session.log` | the session log up to its final line |

**How.** The thread that finds the problem (the exception filter / signal handler on the faulting thread,
`crash::fatal`, the watchdog) copies what it knows into a static job (no allocation: the heap may be broken; for a
fatal error `RtlCaptureContext` / `backtrace()` there), wakes the report writer thread made at start-up and waits; the
faulting thread's state stays as it was (the minidump shows it) and a stack overflow does not need the faulting
thread's stack (the main thread also gets `SetThreadStackGuarantee(64 KB)`). The writer runs steps: the folder and
the first log lines, the minidump, the stack(s) with names (`crash.txt`, also into the log), the game's state
(`diag::log_fatal_state`, `state.txt`), the buffers, the save writes still on their way to the disk
(`storage::wait_pending`, so a save the game finished just before is not lost), the final log line and the log's
copy, the message box, the end (`TerminateProcess` / `_exit`: no `atexit` handlers in a broken program). The waiting
thread watches it: a step that faults (the writer's own exception lands in the same handler, which marks it) or makes
no progress for 15 s is given up and a new writer thread goes on with the next step; after 180 s (not counting the
message box) the program ends anyway. A second problem meanwhile (another thread) waits for the end. The crash mark
of the saves (`card::begin_session`) stays, so the next start checks the saves (docs/INPUT_AND_SAVES.md).

**Watchdog (hangs).** A thread counts the time without a new presented picture (`diag::frame` ->
`crash::frame_presented`); after 10 s (`--watchdog S`, `0` = off) it writes a hang report (all threads' stacks, the
minidump with the hung thread first) and ends the program with exit code 124. Before the session's first picture the
limit is 30 s (start-up: the renderer's pipelines, the first loads). Decisions, what is not a hang:
- the window event pump (`main.cpp`, `crash::Wait`): on Windows the system runs a modal loop inside `SDL_PollEvent`
  while the player drags or resizes the window, and the game presents nothing meanwhile;
- the program's own message boxes (`crash::Wait` in `save_notices.cpp`: the damaged-save messages shown during the
  game's memory card mount);
- the window minimized (between SDL's minimized and restored events; the game normally keeps presenting anyway);
- a debugger attached (`IsDebuggerPresent`, Linux `TracerPid`, macOS `P_TRACED`), and time in which the watchdog
  itself did not run (the computer asleep, the process stopped in a debugger): each count (every 250 ms) counts at
  most 1 s (the watchdog thread looks every 25 ms since 0.2.1, for the stall catcher; the hang count uses every 10th
  look, as before);
- loads are not exempted: the game presents through its loads (loading screens; the presenter is the VI retrace of
  the frames the game copies out), and the longest time between two pictures is far below 10 s: 214 ms in the
  `grand_prix` scenario (20700 frames: boot, menus, the course load, a whole race, results; `--perf-csv`, 2026-10-27;
  9 gaps over 100 ms, all loads). A real hang inside the event pump (SDL) itself is not detected, and the watchdog
  stops when the program ends (`atexit`), so a hang while exiting is not reported.

**Development commands** (input scripts only, `--input`; `diag.cpp`): `!crash` (writes to address 0 on the game
thread, `fzgx_dev_crash`), `!hang` (the game thread sleeps for good, `fzgx_dev_hang`), and to check the other paths
on a system: `!crash-abort`, `!crash-throw` (an exception nobody catches), `!crash-overflow` (a stack overflow),
`!crash-thread` (the write to address 0 on another thread), `!panic` (an OSPanic). Checked 2026-10-27 on Windows: all
of them write their report (throw: `where:` the throwing function; overflow: the whole recursion on the stack).

## Reading a crash report

**Symbols.** The program in the build tree keeps its debug information (RelWithDebInfo: DWARF with the source lines,
and the COFF symbol table). The play folder's copy (`tools/package/make_play_folder.sh`) loses the DWARF (24 MB of
31) but keeps the symbol table, so the report names the functions itself. The build's full program of each version
is kept by its build id: with `--symbols DIR` (every release) as `DIR/<build id>/ProjectZero.exe` (+ `version.txt`),
an archive the developers keep outside the play folder (the script never removes or replaces anything in it); a folder
updated without `--symbols` keeps it as `<play folder>/symbols/<build id>/` (every version; the script never removes
one of them: the ones no longer needed are deleted by hand). The build id is
the program's CodeView GUID and age that lld writes (`llvm-readobj --coff-debug-directory ProjectZero.exe`: PDBGUID and
PDBAge; lldb shows it as the module's UUID). `crash.txt` names it (`program: ..., build id ...`) and, when that
`symbols/<build id>/` folder exists next to the program, gives its path (`symbols with source lines:`); otherwise it
names the program itself, "(the program itself if it has debug information; a play folder's program has none: the
developers keep the full program of build id <id>)". For a build from the tree, the program itself is the symbols
file. `<symbols>` below is the folder of the full program (the archive's or the play folder's copy).

**Source lines of the stack.** `crash.txt` has the command ready (`source lines:`), e.g.

    <llvm-mingw>/bin/llvm-symbolizer.exe --obj=<symbols>/ProjectZero.exe --relative-address 0x295d0 0x94f6
    fzgx_dev_crash
    <source>/src/app/crash.cpp:999:16
    ...

(`--relative-address`: the offsets are from the module's start, as in `ProjectZero.exe+0x295d0`; inlined functions are
listed one per line, innermost first). The same with `llvm-addr2line -f -i -C --relative-address -e <symbols>/ProjectZero.exe
0x295d0`, or with the address `0x140000000 + offset` (lld's image base: `llvm-readobj --file-headers ProjectZero.exe`) and
without `--relative-address`. Offsets of the stack's return addresses point after their call: the report already
subtracts 1 for the names, the symbolizer's line is the call's.

**The minidump in lldb.**

    <llvm-mingw>/bin/lldb.exe -c <report>/ProjectZero.dmp <symbols>/ProjectZero.exe

lldb matches the dump's module by the build id, so the symbols copy is used although the dump names the play
folder's stripped `ProjectZero.exe` (checked: `image list ProjectZero.exe` shows the symbols copy). The faulting thread is selected
(`stop reason = Exception 0xc0000005 encountered at address ...`; a fatal error: 0xe046544c, a hang: 0xe0484e47).
Then `bt` (source lines, inlined frames, arguments), `thread list`, `thread select N`, `frame select N`,
`frame variable`, `register read`, `memory read <address>`; the program's globals are in the dump (`target variable
<name>`). Without a prompt: `lldb -b -c ProjectZero.dmp ProjectZero.exe -o "bt" -o "thread list"`.

## Stalls (a game picture late)

The stutters of 0.2.0 were not shader compiles: the game thread stood still for about a third of a second, usually
followed by two more within 2 s, with a second of gaps in the sound. The stall catcher found the cause in a player's
session: SDL's DirectInput gamepad detection, which ran in the game thread's event pump (fixed in 0.2.1 by the input
thread: docs/INPUT_AND_SAVES.md "Threads / SDL"). The **stall catcher** finds out where the game thread is and what
it waits for when a game picture is late, so that one normal play session names the cause. Code:
`src/app/stall.{h,cpp}` (the catcher), `src/app/stall_stack.cpp` (stack capture and names),
`src/render/stall_marker.h` (the markers), `src/app/crash.cpp` (the watchdog thread that runs it).

**For the player:** nothing to do. The log gets a `stall:` line when the game hangs for a moment; please send the
session log (`save\logs\`) with a report of a stutter, as for any problem (HOW_TO_PLAY.txt). Only if you turn it on
(1.0.1: off by default; before, on by default) does a full look's line name the 5 other programs on the PC that used
the most CPU during the stall (only their program names, such as `chrome`), because another program is a common cause:
the launcher's or the in-game menu's Diagnostics page, "Name other programs: In stall lines" (`settings.ini`:
`[diagnostics]` `name_other_programs = 1`; a settings.ini of an earlier version starts with it off, as its 1 was the
old default, not the player's choice: settings.cpp `migrate`, file version 3). Off, the lines
give only the whole PC's CPU use, and parts of other programs that run inside the game (an overlay such as a screen
recorder's or a chat program's) appear on the stacks as `(another program's module)` instead of their names - also in the stall lines that
a later problem report lists. The setting applies from the moment it is turned off: lines the session log got before
keep their names (a report copies the log as it is), so turn it off before playing for a session without names. Crash
and hang reports always list the program's modules (also other programs' modules loaded into it, and the minidump
has them): they are needed to find a crash. Modules in the Windows folder count as the system's and keep their names;
some other programs install their hook modules there too (a capture or sound overlay's DLL in `System32`).

**The lines.** A stall is 150 ms without a game picture. Every stall gets a line, of one of these kinds:

- **the game's own loading pauses** (`loading`): one compact line each, when the pause ends: its length, the scene,
  how idle the game was, how many of the display's retraces came, its CPU time, the program's page faults and the
  system's CPU use. They never take a full look and never use the limits below. Never in a race's racing state, and
  never when the display's retraces stopped (the rule is under "How"): a loading pause whose retraces stop by the
  second look (300 ms) gets a full look (or a short line) instead, which says so. The game's own disc reads inside a
  loading pause do not count as stopped retraces (no retrace runs while the game thread reads a file; a slow disc
  makes a long read): the line says how long they took.
- **a full look**: the line below, with the game thread's stack, the baton's holder and the other programs. Two looks
  per stall (about 150 ms and 300 ms after the last picture), at most 4 stalls a minute in races and 4 elsewhere, and
  at least one every 5 s during a long slowdown (so a slowdown of many stalls in a row keeps getting stacks).
- **a short line** for the stalls over that limit: the marker, the CPU time, the page faults and the system's CPU use
  (nothing suspended, no process list), and `short line (N full looks in races / outside races in the last minute)`.
- **over before the catcher looked**: a stall that ended before a look was due at one of the catcher's polls (between
  two of them, or the catcher's own thread did not run meanwhile, as when the whole program or the PC stands still)
  gets its line at the next picture, from the pictures' records (a loading line when it was a loading pause).

The full look's line:

    stall: 312 ms without a game picture (after frame 4567, scene MD_GAME / SMD_GAME_TOP, race state SMD_GAME_RACE, in
    a race): the game thread is in vk fence wait (the GPU still draws an older frame) for 290 ms; its CPU time 4 ms of
    312 (it waits) | stack: ntdll!NtWaitForSingleObject+0x14 <- <graphics driver> (5 frames) <-
    render::vk::VulkanBackend::begin_frame+0x5a <- ... <- VIWaitForRetrace+0x81 <- ... <- game_main+0x7b7 <- ... | page
    faults +12 | system CPU 63 % | other programs: clang++ (6) 45 %, <program> 6 % | the next picture came after 354 ms |
    stack taken in 35 us

| part | meaning |
|---|---|
| `312 ms without a game picture`, `second look` | the time from the game's last presented picture to the look (the looks come at 150 and 300 ms, up to 25 ms later); the second look of the same stall says so |
| `after frame N, scene ..., race state ..., then ..., in a race` | the last picture's frame (the log's frame column), the game's scene then (`diag_game.c`; between two scenes the one that ends, as the `scene:` lines count scenes) with game.c's race state during a race scene; `then <what changed>` when the game's own state had changed by the look (or, for a line written from the pictures' records, by the next picture): a new race state (`then race state SMD_GAME_RACE_RESULT`), the race's end (`then no race`) or a new scene (`then MD_SEL / -`: a new mode whose first submode has not started yet; `then the next scene`: between two modes) - the game changes its state before the new state's loading loop runs; `in a race` when the race itself ran during the stall (the race state `SMD_GAME_RACE` of a race the players drive, read from the game's own state at the look; the course intro, machine settings, countdown and results are not "in a race", nor are the title screen's attract race, `MD_TITLE / SMD_TITLE_DEMO`, and replays watched in `MD_REPLAY`, which nobody plays) |
| `(the window is minimized)`, `(a problem report is being written)` | the window was minimized at the look (minimize and restore themselves can stall), or a problem report (F12) was being written by its background thread (the freezes that follow the one the player reported) |
| `in <what> for N ms, within <outer>` | the game thread's innermost stall marker (below): the call that can block it is in, and for how long; `within` names the markers around it. `in no marked call`: it computes, or it waits somewhere without a marker - the stack tells where |
| `its CPU time A ms of B (it waits)` / `(it computes)` | the game thread's CPU time since the last picture, precisely (`QueryThreadCycleTime`: the processor cycles it ran, converted with the time stamp counter's rate measured since the start; the game thread reads its own count at each picture): under half of B it waits (blocked by something else, or not given a processor), else it computes (game, renderer or driver work on this thread). Every full and short line has one of the two |
| `stack:` | the game thread's stack at the look, innermost first, up to 10 frames of the program: the program's functions as `function+offset` (from its own symbol table, as in crash reports; the offset is the call's), other modules as `module!export+offset` (the nearest exported name: a guess for drivers; one 64 KB or more away is no name), `module+offset` (an unnamed frame) or `module (N frames)` (unnamed frames of one module collapsed); `...` = cut. With the privacy setting off, a module of another program is `(another program's module)+offset` (below). `(the rest of the stack was not in memory: not read)`: the copy stopped at a page the system had taken out of memory (below) |
| `main thread: ...` | only when another game thread presented the last picture: the main thread's marker and stack (4 frames) |
| `baton holder: <thread> (game context priority N): in ..., stack: ...` | only when the game thread waits for the game's baton (`game baton wait`: one game context runs game code at a time, `src/port/os/sched.cpp`): the thread that holds it - its name or `thread <id>`, its console priority, its marker and its stack (6 frames). `none yet`: the baton was handed to a context whose thread has not taken it. `(the baton changed hands during the look: now thread N)` / `(the baton was given up during the look)`: the published holder was read again after the captures and had changed (the holder sampled may have ended meanwhile: its stack is then `(no stack)`) |
| `GL presenter: in ...`, `save writer: in ...`, `session log: in ...`, `thread N: in ...` | other threads of the program that were inside a marker since before the last picture (up to 3, the longest first) |
| `page faults +N` | the program's page faults since the last picture (soft and hard; the game thread reads the count at each picture; those of the catcher's own work are left out) |
| `system CPU N %` | the whole machine's CPU load since the last picture (`GetSystemTimes`, read by the watchdog at its first look after the picture: up to 25 ms later) |
| `idle N % of it, M of about K display retraces came (not a loading pause: ...)` | only when the game was idle half of the time or more (the scheduler's idle loop: it waited for the display) and still the stall is no loading pause: `the retraces stopped` (fewer than half of the retraces due came: the game's wait did not end because nothing ran, as when the whole program or the PC stands still), `the retraces stopped for a while` (a second look: too few came, but they came again since the first look), `the retraces had stopped at the first look` (a second look: they came again since), `a race ran` (the racing state at the look: the game does not load then), or a race and the retraces. `(a loading pause at the first look after N ms: idle N %, M of about K retraces; then the retraces stopped: M of about K since)`: the first look found one of the game's loading pauses, the second (300 ms) found that the retraces had stopped since - a freeze inside the loading pause, so this look replaced the loading line; `since, outside N ms of the game's disc reads`: the retraces due since the first look leave the time of the game's disc reads out (no retrace runs during a read) |
| `the catcher's own thread did not run for N ms of it (it got no processor: the whole program or the PC stood still, or other work kept every processor busy)` | the watchdog thread polls every 25 ms; when it did not run for 100 ms or more of the stall, it was not given a processor either: the whole program stood still (or the PC: a driver, the system, memory compression, another program at a higher priority; or the computer slept), or every processor was busy (other programs at the same priority - builds, a game, a video encoder - or this program's own threads: the system shares the processors in turns of some tens of milliseconds, and a thread that waits for its turn behind many busy ones can miss several of them). The strongest sign of a cause outside the game's own work; also on loading and "over before the catcher looked" lines |
| `(module+offset only: the program ended before any stack was named)` | a line written while the program ends, when no stack had been named before in that session: every stack of the line as `module+offset` (the system's loader only, no symbol table; the offset is the address in the module, an RVA, the call's for return addresses) - a first use of the naming code during the end could keep the program from ending (crash.cpp waits at most about 1 s for the watchdog thread, then leaves it). `lldb -b <symbols>/ProjectZero.exe -o "image lookup -a <0x140000000 + offset>"` names a frame of the program (its preferred base) |
| `other programs: name (count) N %` | the 5 programs that used the most CPU from the look on (at least 0.1 s; processes of one name added up), as shares of the whole machine like the Task Manager; `none above 1 %`. Only with the player's setting `name_other_programs` on (off by default since 1.0.1); off: no such part |
| `pipelines meanwhile: N made on the game thread (X ms), M waited for (made by the worker thread: Y ms)` | Vulkan pipelines (`render::Timing`) between the last picture and the next: made on the game thread because nobody made them beforehand (each compiles shaders), or needed while the pre-building worker was making them, so the game thread waited for it (docs/RENDERER.md "Pipelines"); only when there were some. The game thread's markers `vk pipeline creation on the game thread` / `vk pipeline wait` show them while they last |
| `the next picture came after N ms` / `still no picture N ms after the last one` / `the program ended before the next picture` | the stall's length (the time of the first picture after it, as the game thread recorded it), when it ended before the line was written (a line waits for the end, at most 1 s after its look); or the program ended first. `the next picture came within N ms (when exactly was not seen: ...)`: the stall ended, but when the watchdog saw the pictures again, the next one had already left the ring of the last 16 (its own thread did not run meanwhile): N is the time to the newest picture, an upper limit. When a deliberate wait began after the look (0.9.1: the in-game menu opened during the stall), the time says how much of it was that wait: `the next picture came after 2410 ms (1990 ms of them a deliberate wait: the in-game menu, the window not in front with Pause, or a message box)` (`(N ms after the last one, M ms of them ...)` when the program ended first) |
| `short line (N full looks in races / outside races in the last minute)` | a short line (the limit of full looks of its kind was reached): no stack, no baton holder, no other threads, no other programs |
| `stack taken in N us` | how long the game thread stood still for the look (20-70 us measured); above 2 ms `stack taken in N ms (the game thread stood still that long for it)` (a stressed system) |

The loading line:

    stall: 2686 ms without a game picture (after frame 1445, scene MD_TITLE / SMD_TITLE_MEMCARD, loading): the game's
    own pause - it waited for the display without drawing (idle 96 % of it, 161 of about 161 display retraces; its CPU
    time 117 ms of 2686 (it waits)) | page faults +6626 | system CPU 16 %

`N ms` is the whole pause (to the next picture; `N ms or more ... | the program ended before the next picture` or
`| still no picture` when it did not end within 30 s; `N ms or less` when the next picture's time was not seen, as
`within` above); `idle`, the retraces that came (of those due: the time / 16.7 ms), the CPU time and the page faults
are over the whole pause (from the pictures' records), the system's CPU use from the watchdog's first poll after the
last picture to its first poll after the next one. A deliberate wait during the pause (the player opened the in-game
menu in it, the window went behind another with **Pause**, a message box: 0.9.1) is not the game's time: `N ms`,
`idle`, the retraces due and the CPU time leave it out (the menu draws on the game thread: its CPU time inside the
menu is left out too), and the line ends with `| and N ms of a deliberate wait left out (the in-game menu, the window
not in front with Pause, or a message box: the game was paused)` (before `| the program ended before the next
picture` when the player chose **Quit** in that menu). 0.9.0 counted the menu in: a loading pause with the menu open
3.4 s in it said `idle 22 %` and `the retraces stopped during it`. A loading line that waits for the pause's end comes
after 30 s of the game's time (the menu left open does not count). `state.txt`'s longest loading pause leaves such
waits out too. `disc reads at least N ms of it (no display retrace runs during a
read)`: the time the game thread (or the game context that held the baton) spent in its disc reads during the pause
(the markers `disc file read` and `music stream read`, seen at the catcher's polls every 25 ms: each read from its
start to the last poll that saw it, so a lower limit) - long with a cold file cache or a slow drive; that time is left
out of the retraces due for the checks below. A loading pause with `the catcher's own thread did not run for N
ms of it` had a freeze of the whole program or the PC inside it; one with `the retraces stopped during it (fewer than
half of those due came: not only the game's own wait)` too (the retraces were still coming at the second look, 300
ms, and stopped later; those due outside the disc reads). The scene says `then ...` when the game's state changed
before its loading loop - the result after a race (`scene MD_GAME / SMD_GAME_TOP, race state SMD_GAME_RACE, then
race state SMD_GAME_RACE_RESULT, loading`: `game_race_result_init` loads the result's pictures, about 330 ms), the
machine settings from the pause menu, a new mode after Quit or Select Course. More than 20 loading pauses a minute:
the rest are counted, and the next loading line says `N loading pause(s) before this one not listed (at most 20 a
minute)`; their lengths still count for the longest in `state.txt`, and they get the same second check at 300 ms
(one whose retraces stopped gets a full look or a short line, and is no longer counted as a loading pause).

The line of a stall that was over before the catcher looked:

    stall: 402 ms without a game picture (after frame 4600, scene MD_GAME / SMD_GAME_TOP, race state SMD_GAME_RACE, in
    a race): over before the catcher looked (the next picture came first); its CPU time 2 ms of 402 (it waits) | page
    faults +0 | system CPU 14 % | idle 100 % of it, 1 of about 24 display retraces came (not a loading pause: a race
    ran and the retraces stopped) | the catcher's own thread did not run for 402 ms of it (it got no processor: the
    whole program or the PC stood still, or other work kept every processor busy)

Its parts mean what they mean in a full look's line (the CPU time and page faults from the pictures' records); no
stack (the stall was over), no limit.

Other lines: `stall: N ms without a game picture (after frame ..., scene ...) while a problem report reads the
picture and the buffers / a debugger is attached: not examined`; `stall catcher: looks at the game thread when no game
picture came for 150 ms and 300 ms: a line for every stall (...); other programs named` (or `not named (only the
system's CPU use)`) at the start, or `stall catcher: off (...)`; `stall catcher: other programs named / not named ...
from now on` when the player changes the setting in the in-game menu. No look and no line: in the in-game menu
(paused on purpose), while a native message box waits for the player or the system's modal loop runs (the player drags
or resizes the window, or a window menu is open: `GetGUIThreadInfo`), during a crash or hang report, and from the
moment the program ends (the window closed, Quit or Restart now, the end of a scripted run: the end's own waits are not
stalls; the lines of looks already taken are written first). `state.txt` of problem, crash and hang reports lists the
session's last 5 full or short `stall:` lines (or says there were none, or that the catcher is off) and the count of
loading pauses with the longest (`loading pauses (the game's own, not listed above): N in this session, the longest N
ms (after frame ..., scene ...)`); with the privacy setting off at the time of the report, the lines are listed without
the other programs, also those written while it was on.

**Reading it (developers).** The marker and the CPU time answer "waiting or working": a fence or present wait with
little CPU points at the GPU, the driver or another program using the GPU (the other programs' list; a fence wait
blocks on whatever the GPU does, also other programs' work); `in no marked call` with high CPU is work on the thread
(the stack names it); with low CPU it is an unmarked wait (a lock, a page fault storm - the page fault count -, a
system call: the stack's top frames). `game baton wait` means another game context runs game code (a game thread, a
callback context): the `baton holder` part says which and what it does. The window event pump marker covers SDL's
event loop (`SDL_PollEvent` and the handling of each event: a window size change; SDL's gamepad device detection only
with `FZGX_INPUT_THREAD=0` - since 0.2.1 it runs on the input thread, docs/INPUT_AND_SAVES.md "Threads / SDL"); the
system's modal loop inside it is not examined (above). A `loading` line is the game's own design (the console pauses
the same way): only its length matters - an unusually long one, or one with much CPU time or many page faults, is
worth a look. `the catcher's own thread did not run for N ms` (on any line) points outside the game's own work: the
whole program or the PC stood still, or every processor was busy (a high `system CPU` and the other programs' list say
which) - the stack then shows only where the game thread happened to be (usually its idle wait), and
the system's CPU use, the page faults and the other programs are the clues; `idle ... but ... retraces came (not a
loading pause: the retraces stopped)` without it means the game thread itself did not get the processor back after a
wait while the catcher still ran. The source
line of a frame of the program: lldb takes the name and offset as the line shows them, with the symbols file of crash
reports ("Reading a crash report"): `lldb -b <symbols>/ProjectZero.exe -o "image lookup -a
'port::vi::retrace_service+0x8e'"` (checked: the shortened names are found; the offset is the call's, so the line is
the call's).

**Markers** (`fzgx::stall::Block`, `src/render/stall_marker.h`): a scoped object around a call that can block; it
publishes "this thread is in <what> since <time>" in the thread's slot (a thread-local slot of a fixed table, one
cache line per thread, a clock read and a few plain stores, a sequence counter so that the catcher reads a consistent
copy without a lock). Placed around:

| area | markers |
|---|---|
| Vulkan (`vk_device.cpp`, `vk_interp.cpp`, `vk_pipelines.cpp`) | `vk fence wait (the GPU still draws an older frame)` (each frame), `vk fence wait (until the GPU finished this frame)` (a frame read back at once), `vk queue submit`, `vk acquire next image (waits for the display)` / `(without waiting)`, `vk present`, `vk swapchain (re)creation`, `vk device wait idle (swapchain rebuild)`, `vk buffer allocation (VMA)`, `vk image allocation (VMA: textures, EFB copies)`, `GPU readback (a picture read by the CPU)`, `EFB peek snapshot (the game reads EFB pixels)`, `vk pipeline creation on the game thread (not made beforehand)`, `vk pipeline wait (the worker thread is making it)` (both also counted by `render::Timing`: the `pipelines meanwhile` part) |
| OpenGL (`gl_device.cpp`, `gl_draw.cpp`, `gl_present.cpp`) | `gl fence wait (the GPU still draws an older frame)`, `gl fence wait (the upload ring)`, `gl finish (a large upload)`, `gl error and reset check (waits for the driver's thread)` (once a second), `GL readback ...`, `EFB peek snapshot ...`, `gl presenter hand-off (waits until the presenter took the last picture)`, `gl swap (SDL_GL_SwapWindow)` (on the presenter thread `GL presenter`, or the game thread without it) |
| frame interpolation (`gx/interp.cpp`) | `in-between picture (unlocked frame rate: replay and present)` |
| the game's baton (`sched.cpp`) | `game baton wait (another game context runs game code)` (a game context waits until the one running game code gives the baton up; the catcher then names and samples the holder: sched.cpp publishes the holder's host thread at every hand-over) |
| the window (`main.cpp`, `ui/game_menu.cpp`) | `window event pump (SDL_PollEvent)` (SDL's event loop with the handling of each event: VIWaitForRetrace calls the pump each frame), `in-game menu (the game is paused)` (while the menu is open: not a stall). VIWaitForRetrace itself has none: the present runs inside its wait, so a marker there would cover the presenter's work too; the stack shows it |
| controllers (`host_gamepads.cpp`) | the input thread (thread `input thread`): `gamepad update (SDL: device detection, reads)` (up to 1000 times a second), `gamepad open (SDL)`, `gamepad close (SDL)`, `gamepad rumble (SDL)`; the game thread has none (it only reads the input thread's snapshot), except `gamepad restart (SDL: the older gamepads setting)` on the main thread when that setting changes (the in-game menu's pause; SDL's gamepads start again, docs/INPUT_AND_SAVES.md "Older gamepads"). With `FZGX_INPUT_THREAD=0` (the way before 0.2.1) the game thread's `gamepad check (SDL)` (each PADRead), `gamepad rumble (SDL)`, `gamepad rumble off (SDL)` |
| disc and music (`dvd.cpp`, `adxt.cpp`) | `disc file read (open, seek, read)`, `music stream read (ADX)` (the catcher also recognises these two by their text as the game's disc reads: their time is left out of a loading pause's later checks, "How") |
| sound (`output.cpp`) | `audio device information (SDL)` (once a second, the log's checks), `audio volume (SDL)`, `audio device pause / resume (SDL)`, `audio device switch (SDL)` |
| saves (`storage.cpp`) | `save file write`, `waiting for saves to reach the disk`, `save file flush to the disk` (thread `save writer`) |
| diagnostics (`session_log.cpp`, `problem_report.cpp`) | `session log write` (the game thread at each frame, thread `session log`), `problem report (reading the picture and the buffers)` (not examined) |

**How (decisions).**
- The game thread records each picture (`stall::presented`, after the present): the time, its own CPU cycles
  (`QueryThreadCycleTime`), the scheduler's idle time (`port::idle_ns`), the display's retrace count
  (`port::vi::retrace_count`), the program's page faults
  (`GetProcessMemoryInfo`) and the renderer's pipeline counters, in a ring of the last 16 pictures (lock-free: the
  frame number is written last). So the stall's start and end and the counters' baselines are the pictures' own, not
  the watchdog's: a picture that came between two of its looks, or two pictures in one look's time, are told apart.
- The watchdog thread (`crash.cpp`) looks every 25 ms: one atomic load (the newest picture) and a clock read while
  pictures come, plus the system's times (`GetSystemTimes`, a few microseconds: not on the game thread) at its first
  look after each new picture, and at a look that finds no new picture since its last one the markers of the game
  thread and the baton's holder (the game's disc reads, below; a few atomic loads). The hang report counts every 10th
  look (every 250 ms) exactly as before. A "picture" is
  a game frame presented (`diag::frame`); the in-between pictures of the unlocked frame rate do not count.
- When: 150 and 300 ms after the last picture (`FZGX_STALL_MS=150,300`; one value: one look; `0`: off), only after the
  session's third picture. The kind is decided at the first look and checked again at the second and at the stall's
  end (below); every stall gets at least a short line; the game's loading pauses get their
  own kind and never use the race's limit; "in a race" is the racing state only:
  - **loading**: all three of:
    - the game was idle at least half of the time since its last picture - the scheduler's idle time (`port::idle_ns`:
      no game context could run, the game thread sleeps in `wait_until` until its next deadline) grew by half the
      stall or more. That is the game waiting for the display's retrace without drawing a picture, which is how it
      loads: `som_read_byte` (main/som.c) starts a disc read of the next chunk and waits in `VIWaitForRetrace` until it
      is done, one chunk per retrace (the name entry's pictures about 270 ms, the title's attract race 2.7 s, a course
      a few seconds), and its other loading loops do the same;
    - the display's retraces it waited for kept coming: at least half of those due (the time since the last picture /
      16.7 ms; `port::vi::retrace_count`, recorded with each picture). The idle time counts whole sleeps of the idle
      loop (`idle_sleep`, 250 us each), so when the whole program or the PC stands still while the game thread waits
      there - a driver, the system, memory compression, every core busy when it should wake - the freeze counts as
      idle too; but then no retrace comes, because the retrace service runs in that same loop (and after a freeze it
      runs at most 4 missed retraces at once, `vi.cpp`). Measured: the game's loading pauses 15 of 15 up to 161 of 161
      retraces, the test freeze (`:idle`, below) 1 of 9;
    - no race in its racing state during the stall (`diag_game_scene_code_kind` 2 or 3: the race state
      `SMD_GAME_RACE`, the title's attract race and replays included): the game does not load then. Read from the
      game's own state at the look (`diag_game_scene_code`, on the watchdog thread), not from the last picture: the game
      changes its state before the new state's loading loop - game.c sets the new race state (the result, the machine
      settings from the pause menu) and _prolog.c the new mode (after Quit or Select Course, the end of the title's
      attract race) before the new one's init loads - so the last picture still shows the race racing (a label taken
      from it would put the result's ~330 ms load and the pause menu's 0.4-1.5 s loads "in a race"). A stall that was
      over before a look takes the racing state of its next picture.
    A real stall leaves the scheduler busy anyway: a GPU fence or present wait (inside the retrace service, not idle),
    work on the thread, a page fault storm, a lock, a wait for the baton (another context runs), a disc read that
    blocks (the read itself is not idle), another program taking the processor while the game thread runs game code.
    (The first look takes the time as it is: a stall that starts with a long disc read gets a look that names the
    read. The later checks below leave the game's disc reads out.)
    A loading pause gets one compact line when it ends (no suspend, no process list), at most 20 a minute
    (`FZGX_STALL_LOADING_PER_MINUTE=N` for tests, 0: none; the rest counted, also in `state.txt`'s count; they still
    get the second check below, without a line unless it finds a freeze).
  - **race**: the race state `SMD_GAME_RACE` of a race the players drive at the look (`diag_game_scene_code_kind`
    returns 2: the machines race; not the course intro, machine settings, course view, countdown or results, which
    count as elsewhere; not the title screen's attract race, `MD_TITLE / SMD_TITLE_DEMO`, nor a replay watched in
    `MD_REPLAY`: `diag_game_scene_code_kind` returns 3 for them, which counts as elsewhere - nobody plays them - but is
    never loading either);
  - **elsewhere**: the rest.
  Checked again:
  - **at the second look** (300 ms): a loading pause gets a second check instead of a look - while the retraces keep
    coming since the first look it stays a loading pause (no stack); when fewer than half of those due came since,
    it turned into a freeze (the game, the program or the PC stood still in the middle of a loading pause): a full look
    (or a short line, by the limit) replaces its loading line and says `a loading pause at the first look ..., then
    the retraces stopped ...`. A loading pause over the 20 lines a minute gets the same check. A full
    look that only the racing state kept from being a loading
    pause (the game idle and the retraces coming) becomes a loading line when the race has left its racing state by
    the second look and the game still waited (idle half of the time since its last picture and the retraces
    coming, both since the last picture and since the first look, the game's disc reads left out); its full look is
    taken back from the limit.
  - **at the stall's end**: such a look (a full look or a short line that only the racing state kept from being a
    loading pause) becomes a loading line when the next picture is no longer in the racing state, the game was idle
    half of the whole stall or more and at least half of the retraces due came over the whole stall (and at the second
    look). The look read the racing state too early then: a scene change can load a module before the old mode ends.
  - A loading line whose retraces stopped later than the second look (fewer than half came over the whole pause) says
    `the retraces stopped during it`.
  - **the game's disc reads**: these later checks leave the time of the game's own disc reads
    out of the stall's time - the retraces due, and the idle share. The port reads the disc's file at once on the game
    context that asks (`dvd.cpp` `read_entry`, also for the game's asynchronous reads, and the music stream's reads in
    `adxt.cpp`), where the console's drive worked beside its retraces: during a read neither the scheduler's idle loop
    nor the retrace service runs, and after it the retrace service runs at most 4 of the retraces missed. Without this,
    a loading pause with more than about 75 ms of reading between the two looks (a cold file cache, a hard disk) would
    be taken for a freeze at the second look ("then the retraces stopped", one of the 4 full looks a minute), and a long
    loading line could say `the retraces stopped during it`. The catcher sees the reads by the markers `disc file read
    (open, seek, read)` and `music stream read (ADX)` as the innermost marker of the game thread or of the baton's
    holder (the game context that runs game code - the one that reads), at each of its polls (every 25 ms) while no
    picture comes: each read from its start (the marker's own time) to the last poll that saw it - a lower limit (up to
    25 ms of a read's end, and reads shorter than a poll interval between two polls, are not counted). A real freeze in
    the game's wait for the display stops the retraces outside any read and is still found (the test
    `:suspend-in-loading` below); a freeze inside a read cannot be told from a slow read and counts as loading, with its
    time in the line (`disc reads at least N ms of it`). The first look takes the time as it is (above).
  A stall that ended before a look was due at a poll gets its line when the watchdog sees the next picture: every
  interval between two pictures since the last one it saw is checked (after the catcher's own thread did not run for a
  while, several pictures may have come, and the stall may lie between two of them), and one of 150 ms or more that no
  look saw gets a line from the pictures' records: a loading line by the same rule, else "over before the catcher
  looked". Only two pictures with consecutive frame numbers make such an interval: the ring keeps the last 16
  pictures, so when the catcher's own thread did not run for longer than that while the game went on, the first
  picture still in the ring after the last one seen is many frames later, and that gap is no stall (a check
  found it: the catcher alone held back 600 ms - `FZGX_TEST_STALL=600@F:idle-all;1@F:idle` - gave a made-up
  `384 ms ... in a race: over before the catcher looked` in the race and a made-up `loading` line in the menus while
  the game presented every frame; now no line). Without this, a freeze of the whole program would get no line at all
  when the game presented its next picture before the watchdog woke - as it did in each of the 6 runs measured of the
  test freeze `:idle-all` below. The watchdog also keeps the longest time it did not run during the stall (from the end
  of one poll to the start of the next; 25-40 ms normally) and every line says so from 100 ms on. A stall that a look
  saw ends with its next frame's picture too: when the ring no longer has that picture (the watchdog's own thread did
  not run while more than 16 came), the line says the next picture came `within` N ms of the last (the newest picture's
  time: an upper limit; before, the oldest picture still in the ring was taken, which overstated the stall) and the
  stall's kind is not checked again at its end.
  Race and elsewhere each have their own limit of full looks: 4 a minute (`FZGX_STALL_PER_MINUTE=N` for tests), and one
  at least every 5 s however many came before (a long slowdown); a stall over the limit gets a short line. While the
  window is minimized or a problem report is written in the background the stall is examined and its line says so (a
  freeze can happen then too, and the follow-up freezes of a cluster usually come while the report of the first is
  written). A debugger attached, or the game thread reading the picture for a problem report, at the stall's first look:
  a line says the stall is not examined (decided at the first look only: a second look that finds the game thread
  reading the picture for a report that was asked for after the first look is taken, and its line names the marker).
  Deliberate waits get no look and no line: the in-game menu, native message boxes and the in-game menu's pause
  (`crash::Wait`, deliberate by default; the window event pump's `crash::Wait(false)` counts for the hang report only),
  the pause while the game window is not in front, the system's modal loop (`GetGUIThreadInfo`: moving, sizing, a
  window menu), a crash or hang report in progress. A gap between two pictures in which a deliberate wait ended is left
  out too, also when the wait was over before the first look (`crash::deliberate_waits_ended`, kept with each picture:
  a pause of about 0.15 s, the window back in front at once, gave a stall line before). A deliberate wait that begins
  after a stall's first look still gets no look, but its time is left out of that stall's line (0.9.1, above):
  `crash::deliberate_wait_ns` (the time inside deliberate waits so far, nested ones once; each picture's record keeps
  it) and `crash::deliberate_wait_cycles` (the game thread's CPU cycles inside them). The whole visit of the in-game
  menu is a deliberate wait, its first opening's start of the UI included.
- The end of the program (`stall::stop`: the event pump when the window closes or the in-game menu quits or restarts;
  an end-of-program handler registered at the first picture, so it runs before the other diagnostics' handlers) ends
  the looks; the watchdog writes the lines of looks already taken (waited for at most 100 ms). Those lines name stacks
  only when a stack was named before in the session (`stall::stacks_named_yet`); else module+offset only
  (`stack_text_plain`: the system's loader, nothing kept). The reason: a first use of the naming code inside `exit()`
  once hung the program's end (found by a check: a static made at its first use registers its destructor with
  `_crt_atexit`, which waits for the C runtime's exit lock that `exit()` holds while its handler joins the watchdog
  thread; those statics are now never destroyed). Two more guards against any such hang: crash.cpp's
  `stop_watchdog` waits at most about 1 s for the watchdog thread to leave its loop and then leaves it to the system
  (`watchdog: its thread did not end within 1 s at the end of the program: left to the system`; the process's end
  stops it), and the stall lines it had not written yet are then missing. Leaving it: `stall::abandon` first (from
  then on the catcher writes nothing - the end goes on and closes the session log), and every object the watchdog
  thread uses is never destroyed (the catcher's state, its recent lines, the loading pauses' longest, the test
  switches, crash.cpp's watchdog lock), so a thread still inside a look or a line when the C++ end destroys static
  objects touches no freed memory (otherwise that would be a use-after-free window). When the
  watchdog thread was busy in a look for longer than `stall::stop`'s 100 ms, it writes the lines of looks already
  taken once more after its loop (`stall::last_poll`, within the 1 s), instead of losing them.
- Only real-time sessions with a window (players' runs, real-time scripted tests): never with `--virtual-time` or
  `--headless` unless `FZGX_STALL_FORCE=1`. It never changes what the game sees (it reads only; the game thread
  stands still for some microseconds per full look), so test runs would be identical with it anyway. The game's baton
  is published by `sched.cpp` at every hand-over (two atomic stores; the game never reads them).
- The threads: the main thread's handle is opened at the catcher's start and each presenting thread (the game thread)
  opens its own at its first picture; these handles are kept for the whole run and never closed (an open handle keeps
  its thread's id from being reused), so these threads are certainly the ones with those ids and need no other check
  (otherwise a clock set back - a time sync step or a manual change - would make the creation-time check below refuse
  them until the clock caught up, and the full looks would have no stack and no CPU label). Other threads - the baton's
  holders, which can be short-lived game context threads such as the JPEG decoding thread of each video frame - are
  opened by their ids (`stall::open_thread`): only threads of this program, and not a thread created after the id was
  read (a thread id is reused once its thread ended); the handle stays open while the id stays the same,
  which keeps the id from being reused. That check compares creation times with the system's clock: after the clock
  was set back, a holder made before the change is refused (its stack `(no stack)`) until the clock catches up. The
  published holder is read again after the captures, and the line says when it changed. (Thread creation times may be
  coarse, about 16 ms: a thread that reused the id within the same clock tick would still be taken - it needs the
  holder to end and another thread to get its id within microseconds of the look.)
- The look: the thread's TEB (its stack's limits) is read with `ReadProcessMemory`, which fails cleanly - Windows
  frees a thread's TEB when the thread ends, also while a handle of it is open (a holder
  thread that ended between the look's reads would have crashed the watchdog thread). Before the suspend
  `QueryWorkingSetEx` says which pages of the thread's stack are in memory; then `SuspendThread` (it fails for an
  ended thread), `GetThreadContext`, the TEB again, a copy of the used part of the stack (up to 1 MB, the program's
  stack size) into a static buffer with `ReadProcessMemory` - from the stack pointer up to the first page that is not
  in memory, so a stack paged out under memory pressure never keeps the thread suspended for a disk read (the frames
  above it are left out, and the line says so) - and `ResumeThread`; nothing else while the thread stands still: no
  allocation, no lock, no logging, no symbol or unwind-table lookup (it may hold the heap's, the loader's, the log's or
  the function tables' lock: any of those would deadlock).
- The walk of the copy: values that point into the copied range are moved into the copy, then the catcher's own
  interpreter of the x64 unwind codes (`stall_stack.cpp` `unwind_step`, as Microsoft's "x64 exception handling"
  describes them and `RtlVirtualUnwind` runs them: pushes, allocations, the frame register, saved registers, machine
  frames, chained entries, version 2's epilogue codes skipped - one slot each, as `llvm-readobj --unwind` shows
  Windows 11's ntdll) unwinds it with `RtlLookupFunctionEntry`'s unwind data. Every stack read goes through a reader
  that only reads inside the copy and its zero margin: a wrong value - a stale return address, a frame register that
  holds something else, a misread frame - ends the walk, never the program (unlike
  `RtlVirtualUnwind`, which reads wherever the registers point, and its epilogue emulation decodes constants at the
  instruction pointer). The first frame may be in an epilogue (the thread was stopped there): `add rsp, n` /
  `lea rsp, [frame register + n]`, pops, `ret` are recognised and the epilogue's rest is run instead (a tail call's
  `jmp` is not: a first frame stopped in such an epilogue may give a wrong second frame, still read inside the copy).
  A first frame without unwind data (a system call stub - or an overlay's hook or a JIT stub) is unwound by its top
  stack slot only when that slot points right after a call instruction in a loaded module's code. Tested: the walk
  gives the same return addresses as the system's `RtlCaptureStackBackTrace`, misleading stacks end the walk, a first
  frame in an epilogue. The baton holder and, when another thread presented, the main thread are captured the same
  way. The names come from the crash reports' `Symbolizer` on the watchdog thread (the program's COFF symbol table,
  which the play folder's exe keeps; dbghelp for system modules, initialized once per process under one lock that the
  crash reports' minidump takes too).
- The line waits for the stall's end (a full look's at least 0.1 s after the look, so that the other programs' CPU
  use is measured over a useful time), or 1 s after the look if the stall goes on (a hang report follows at 10 s); a
  loading line waits for the pause's end (up to 30 s).
- Privacy: the other programs are named only when the player turns the setting `name_other_programs` on (Diagnostics
  page, applied at once; off by default since 1.0.1, on before: they are a common cause, and only their program names
  are logged); off - the default - no process list is taken at all, and stack frames in other programs' modules are
  shown as `(another program's module)+offset`. Ours (named): the modules in the program's own folder (the program,
  `SDL3.dll`; not a folder below it) and every module in the Windows folder (the system's: ntdll, kernel32,
  KERNELBASE, user32, win32u, gdi32 ...; and the graphics driver's, which Windows keeps in
  `System32\DriverStore`). Anything else - an overlay's hook (a screen recorder's, a game store's or a chat
  program's), a Vulkan layer another
  program installed, an antivirus hook - is another program's. But some other programs install their hook modules
  into the Windows folder (a graphics driver's capture proxy in `System32`; some sound overlays' hooks are said to
  be there too): those count as the system's and keep their names (documented, not filtered: the rule stays simple
  and the driver's own modules must keep theirs). `state.txt` follows the setting at the time of the report: lines
  kept from before are listed without the other programs then. Scope (documented, not
  filtered): the setting applies from the moment it changes - the session log's lines written before keep their
  names, and every report copies the session log as it is; crash and hang reports always list the program's modules
  (their stacks and the minidump name every module, other programs' included: needed to find a crash).
- Windows only (other systems would need a signal-based capture: a signal handler that copies the stack); there
  `start()` says `stall catcher: not on this system yet`, the markers cost nothing more and `app_stall_catcher` skips.

**Swapchain lines** (Vulkan, `vk_device.cpp`): every swapchain is logged with its reason and cost:
`render: swapchain made (for the window): 1280x720, 3 images BGRA8, vsync (FIFO), 521.1 ms` and
`render: swapchain rebuilt (<reason>): 1280x720 -> 2560x1440, 3 images BGRA8, vsync (FIFO), 12.6 ms (GPU idle wait 0.4 ms)`
with the reasons `the window was restored` (after minimizing: a zero-sized window has no swapchain),
`suboptimal at present (VK_SUBOPTIMAL_KHR)`, `out of date at present / at acquire / at an early acquire
(VK_ERROR_OUT_OF_DATE_KHR)`, and `the window's size or the vsync setting changed` (`on_window_resized`, `set_vsync`).

**Cost.** Per marker a clock read and a few stores: 26-28 ns entered and left (measured by `stall_capture`; a headless
race frame passes about ten markers); per present (only while the catcher runs) a clock read, two system calls (the
thread's CPU cycles and the page faults: about 0.6 us together, measured on the test PC) and some atomic
stores; the watchdog's looks a few microseconds every 25 ms while pictures come. A caught stall: a full look stands
the game thread still 20-70 us per look; on the watchdog thread two lists of the system's processes (a few ms each;
none with the names off) and the names (the first time the program's symbol table is read: tens of ms); a short or
loading line suspends nothing. To measure the markers in the game: a build with the compile definition
`FZGX_STALL_MARKERS_OFF` (`cmake ... -DCMAKE_CXX_FLAGS=-DFZGX_STALL_MARKERS_OFF`) has empty markers; compare
`vk_guard.py record <build> <out.json> --only perf` of both builds, run one after the other (on a PC loaded
by other builds and tests, two rounds each: medians off 12.3 / 9.9 ms, on 10.6 / 5.5 ms per frame - no measurable
cost; the load fell during the runs).

**Tests.** `stall_capture` (tests/app/test_stall.cpp): nested markers as another thread reads them, a thread's slot
freed when it ends, the stack of a sleeping helper thread captured from another thread, which must name its function
(`stall_test_sleeper`) and stand still less than 50 ms, a stack whose top page was taken out of memory
(`VirtualUnlock`), which must be copied and walked up to that page only, two stacks made to mislead the walk (a thread
that spins in a code stub without unwind data with its frame pointer at memory nobody may read, its top stack slot (a)
a stale code address inside a function with a frame pointer, (b) a real return address into it - the walk must end
after one and two frames without reading the forbidden memory; the first version of the walk crashed on it), the walk
against the system's own (`RtlCaptureStackBackTrace` taken by a thread in a chain with a frame pointer function and
saved registers: the same return addresses), a first frame in an epilogue (a stub with unwind data registered at run
time, a thread created suspended with its registers set into the stub's body, its epilogue's start and after its
`add rsp`: the return address is found each time), 400 short-lived threads captured as they end (no crash; an ended
thread gives no frames), `open_thread` refusing a thread created after the id was read, the CPU time: `cycles_to_ms`
converts the processor's time stamp counter at its rate (the counter's count over a measured 100 ms within 1 % and
0.5 ms: independent of the PC's load), and a thread that computes 300 ms - its cycle time is no longer than the time
between the readings and agrees with `GetThreadTimes` within 3 clock ticks (15.6 ms each) and 15 % (GetThreadTimes
gives each tick to the thread running when it comes, a sample that a thread preempted many times on a busy PC can miss
by a few ticks, and the cycle count includes the interrupts served meanwhile: 291 against 250 ms was seen in a full
ctest run; a wrong conversion, the wrong thread's count, about 0, or a count that includes sleeping are far outside)
- and then sleeps 200 ms (almost none), the rule for our modules
(`our_module_path`), and a module of "another program" (`stall_test_foreign.dll`, tests/app/stall_foreign.c, built
into a folder of its own) on a thread's stack: named with the names on, `(another program's module)+offset` with them
off while the program's and the system's frames keep their names; the same stacks without names (`stack_text_plain`:
module+offset, the foreign module hidden with the names off; `stacks_named_yet` false until the first `stack_text`).
`app_stall_catcher` (tests/app/check_stall.cmake, about 32 s; skipped without FZGX_DATA or where the catcher is not
available): three real-time runs in a window that is never shown, from the boot with the memory card prompt answered
at frame 400 (tests/app/stall_boot.txt), with the development switch
`FZGX_TEST_STALL=<ms>@<frame>[-<to>][:<marker>][;...]` (entries separated by `;`, or by a comma followed by the next
entry's `<ms>@`, so a marker name may contain commas; entries with `<ms>` 0 or less are left out; the game thread
stops at that presented frame, or with `<frame>-<to>` (0.9.1) at every presented frame of the range, with one `stall
test:` line for the range (the entries below that arm something for later arm it at `<frame>`): asleep inside a
marker of that name, or busy in `fzgx_test_stall_busy` without one; `:baton` - a test game context of the highest
priority takes the baton and keeps it, asleep, so the game thread waits for it; `:minimized` - asleep while the
catcher is told the window is minimized; `:idle` - at its next wait for the display it stands still in
`fzgx_test_idle_freeze` with the scheduler's lock held, so no game context runs and no retrace comes, the time counted
as idle as it passes: what the catcher sees when the whole program or the PC stands still while the game waits for the
display, which the old loading rule took for a loading pause; `:idle-all` - the same while the catcher's own thread does
not run either; `:end-hang` - at the program's end the watchdog thread stays in its last flush, as if stuck on its way
out; `:suspend-in-loading` - at the catcher's first look at the next loading pause a helper thread suspends the game
thread for that long, outside a disc read, a loading pause that turns into a freeze; `:slow-read-in-loading` - the
helper thread holds the game's next disc read in that pause still instead, a slow disc; `:menu-in-loading` (0.9.1) - at
the catcher's first look at the next loading pause the in-game menu is asked to open, as the player pressing its key
during the pause: it opens at the game's next event pump (`stall::set_test_menu_opener`, which main.cpp sets to the
menu's request; `<ms>` is unused, give 1). The first
run stops the game thread for 600 ms in four of the ways and 400 ms in the `:idle` way, and holds the name entry's
loading pause's next disc read after the first look for 200 ms (`:slow-read-in-loading`, armed at frame 400: across
the second look); its session log must have a
line naming the marker `test stall marker (open, seek, read)` with `(it waits)`, one with `fzgx_test_stall_busy` on
the stack and `(it computes)`, one with `fzgx_test_idle_freeze` on the stack that is no loading line and says the
retraces stopped, one in the baton wait naming the holder (`test baton holder`, its marker and its stack), one
labelled `(the window is minimized)`, the name entry's loading pause as a `loading` line with its retraces, page faults
and system CPU and `disc reads at least N ms of it` (N at least 100), never `then the retraces stopped`, other
programs, and no short line. The second run has `name_other_programs = 0` and one full look a
minute (`FZGX_STALL_PER_MINUTE=1`): three stalls about 1.1 s apart all get lines, at least one a short line, the busy
one `(it computes)`; no other programs, and a full look's stack still names the system's modules; from frame 150 the
catcher reads the system's clock a day early (`:clock-back`, as after the clock was set back), and the game thread's
stack and CPU time must still be read (before, open_thread's clock check refused it); and an `:idle-all`
freeze gets a line (usually "over before the catcher looked": the game presents before the watchdog wakes) that says
the catcher's own thread did not run, not a loading line; with `FZGX_STALL_LOADING_PER_MINUTE=0` (no loading pause
listed, each only counted) and `:suspend-in-loading` armed at frame 400, the name entry's loading pause, over that
limit, turns into a freeze and must still get the second check and its line `a loading pause at the first look ...,
then the retraces stopped`. The third run (`--frames 130`) is busy at its last frame, so
the stall's lines are written while the program ends - as module+offset when no stack was named earlier in that run -
with `:end-hang` (60 s): the program must still end with exit code 0 within 45 s, saying `watchdog: its thread did not
end within 1 s ...`. Every full and short line of the runs has its `(it waits)` / `(it computes)` label (presence only:
times vary with the PC's load).
`app_stall_catcher_race` (tests/app/check_stall_race.cmake, about 3 minutes, full tier only):
tests/scenarios/title_to_race.txt in real time to frame 9900 (the race's result comes at about frame 9610-9690) in a hidden
window, with `FZGX_STALL_PER_MINUTE=100` (the checks need full looks; on a busy PC other stalls could use up the 4 a
minute and turn one into a short line); `:idle` at frame 1700 (the title's attract race in its racing state; the
freeze comes at the game thread's next idle sleep in a wait for the display, and on a busy PC the game can be late with
its frames for some pictures - it finds the retrace already past and does not wait - so its line may name a later
frame: the checks accept up to 49 later, as at 4500 and 4600, and 29 / 49 later in app_stall_catcher)
must give a full look without `in a race` and without `loading`; `:suspend-in-loading` armed at 2900 suspends the game
thread for 400 ms at the first look at the machine select's loading pause, whose second look must replace the loading
line by a full look saying `a loading pause at the first look ..., then the retraces stopped`; `:idle` at 4500 (the
race) a full look `in a race`,
never `loading`, with the stack in `fzgx_test_idle_freeze`, page faults, system CPU and `(not a loading pause: a race
ran and the retraces stopped)`, and `:idle-all` at 4600 a line `in a race` saying the catcher's own thread did not
run; at 4300 `600@4300:idle-all;1@4300:idle` holds back the catcher's own thread alone for 600 ms while the game goes
on (the entries of one frame run in order and the idle freeze has one slot, so the game's freeze is 1 ms): the ring
of pictures wraps meanwhile, and no `over before the catcher looked` line may come of it; the real loading pauses before GO must still be `loading` lines (at least 4; 8 on an idle PC: 251 to 2686 ms,
every retrace due came), and no line of the racing state may be `loading`. The stall after the race's last picture
(the result's loading pause, `game_race_result_init`) must be the loading line `race state SMD_GAME_RACE, then race
state SMD_GAME_RACE_RESULT, loading`, never `in a race`. (0.9.1, looked at, not checked by the test: its session
log on the test PC has no `frame rate: the game ran at` line, nor have real-time runs of title_to_race.txt at a fixed
60 and unlocked: the game's own slow scenes give none.)
`app_diag_lines` (tests/app/check_diag_lines.cmake, about 15 s, quick tier, 0.9.1; skipped without FZGX_DATA or where
the stall catcher is not available): one real-time run from the boot in a window that is never shown
(tests/app/diag_lines.txt: the memory card prompt answered at frame 400, the in-game menu opened at frame 500;
`FZGX_MENU_TEST=close:120`), with `FZGX_TEST_STALL=25@220-380;1@400:menu-in-loading`: the game slowed to about 30
game frames a second for frames 220-380 gives exactly one `frame rate: the game ran at N ...` line (N 10-49, its
frames within 40 of 220 and 380); the in-game menu opened in the name entry's loading pause is left out of its
loading line (`| and N ms of a deliberate wait left out`, the game idle half of it or more, not `the retraces stopped
during it`); no slow-frame line of 900 ms or more (the menus' time is left out); both menu visits logged. Without the
fix the loading line said `idle 16 %`, `16 of about 94 display retraces` and `the retraces stopped during it`, and a
`slow frame: 1564.8 ms`.
