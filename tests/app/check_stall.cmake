# The stall catcher in a real session (docs/DIAGNOSTICS.md "Stalls"; ctest app_stall_catcher):
#   cmake -DEXE=<ProjectZero> -DOUT=<folder> -P check_stall.cmake
# Needs FZGX_DATA (skipped without); Windows only (elsewhere the catcher says it is not there yet: skipped). Two
# real-time runs (not virtual time: the catcher only runs in real time) from the boot (tests/app/stall_boot.txt: the
# memory card prompt answered at frame 400) in a window that is never shown (FZGX_HIDDEN_WINDOW=1, --null-audio, a
# 1280x720 window from settings.ini). The development switch FZGX_TEST_STALL stops the game thread for 600 ms at a few
# presented frames; the session log must have a line for each:
#   run 1 (the default settings: other programs named; FZGX_STALL_PER_MINUTE=100, so that every stall gets a full
#   look), --frames 520:
#     frame 200: asleep inside a stall marker named "test stall marker (open, seek, read)" (a name with commas: the
#                switch's entries are separated by ';') - the line names the marker and says the thread waits;
#     frame 260: busy in the function fzgx_test_stall_busy - the stack names the function, the line says it computes;
#     frame 320: a test game context takes the game's baton and keeps it - the game thread is in the baton wait, and
#                the line names the holder thread, its marker and its stack;
#     frame 290: 400 ms standing still at its next wait for the display with the scheduler and the retraces held back,
#                the time counted as idle (what the catcher sees when the whole program or the PC stands still while
#                the game waits for the display) - a full look, not a "loading" line: the stack names
#                fzgx_test_idle_freeze, the line says the game was idle but no retraces came, with page faults and the
#                system's CPU use (its line may name a later frame, up to 319, as run 2's at 300 up to 349: the
#                freeze comes at the game thread's next idle sleep in a wait for the display, and on a busy PC the game
#                can be late with its frames for some pictures, finding the retrace already past - the race test saw 11
#                pictures; the stack and the scene say which stall it is);
#     frame 360: asleep while the catcher is told the window is minimized (a hidden window cannot be minimized) - the
#                line is examined and says "(the window is minimized)";
#     about frame 463: the game's own loading pause of the name entry (it loads its pictures a disc chunk per display
#                retrace, without drawing: about 270 ms) - a compact "loading" line with the retraces that came, the
#                page faults and the system's CPU use. Armed at frame 400 (":slow-read-in-loading"): from the catcher's
#                first look at that pause, its next disc read is held still for 200 ms (a slow disc: a cold file cache,
#                a drive that spins up), across the second look (300 ms). No retrace runs during a read, but the read
#                is the game's own loading: the pause must stay a loading line that names the reads' time ("disc reads
#                at least N ms of it", N 100 or more: the held read is seen from its start to the catcher's last poll
#                during it, about 175-210 ms, less when a busy PC delays the catcher's polls; the pause's own reads
#                from the file cache take well under 1 ms), never a full look "... then the retraces stopped".
#     At least one line names other programs ("other programs:"; [diagnostics] name_other_programs = 1 in settings.ini:
#     off by default since 1.0.1).
#   run 2 ([diagnostics] name_other_programs = 0 in settings.ini; FZGX_STALL_PER_MINUTE=1: one full look a minute, and
#   one at least every 5 s; FZGX_STALL_LOADING_PER_MINUTE=0: no loading pause gets a line, each is only counted),
#   --frames 520: stalls at frames 200 (marker), 230 (busy) and 260 (marker), about 1.1 s
#   apart: each gets a line, at least one of them a short line (no stack: the limit), the busy one says it computes;
#   the lines have the system's CPU use but no "other programs:" part, and a full look's stack still names the system's
#   modules. From frame 150 the catcher reads the system's clock a day early (":clock-back", as after the clock was set
#   back): the game thread's stack and CPU time must still be read (its handle is kept; only short-lived threads are
#   checked against the clock). At frame 300 the idle freeze of run 1 while the catcher's own thread stands still as
#   long (":idle-all": the whole program standing still): a line (a look's, or "over before the catcher looked" when
#   the game's next picture came first) that says the catcher's own thread did not run, and no "loading" line.
#   Armed at frame 400 (":suspend-in-loading"): at the catcher's first look at the name entry's loading pause (about
#   frame 463; over the loading lines' limit, so not listed) the game thread is held still for 400 ms outside a disc
#   read - a freeze inside a loading pause: the second look (300 ms) must still check it and replace it with a line
#   (short, by the limit of one full look a minute) that says "a loading pause at the first look ..., then the
#   retraces stopped" (a loading pause over the limit gets the second check too, and a line when it finds a freeze).
#   run 3 (the end of the program; --frames 130): the game thread busy for 400 ms at the last frame, so the stall's
#   lines are written while the program ends; with FZGX_TEST_STALL's ":end-hang" the watchdog thread then stays in its
#   last flush for 60 s, as if stuck on its way out. The program must still end (crash.cpp waits about 1 s for that
#   thread, then leaves it to the system: "watchdog: its thread did not end within 1 s ...") with exit code 0 within
#   the run's time limit; when no stack was named before in that run, the ending lines show stacks as module+offset
#   only ("(module+offset only: the program ended before any stack was named)").
# Every full or short line says whether the game thread waits or computes. Only the parts' presence is checked (times
# vary with the load of the PC). Also: the catcher's start line and the swapchain's log line.
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("stall catcher test skipped: FZGX_DATA not set")
  return()
endif()
set(input "${CMAKE_CURRENT_LIST_DIR}/stall_boot.txt")
set(run_timeout 100)  # seconds per run (each takes 5-15 s)

# One run: its session log in `out_var` (`env`: one more VAR=value setting for the run, or "").
function(stall_run name settings frames per_minute env stalls out_var)
  set(dir "${OUT}/${name}")
  file(REMOVE_RECURSE "${dir}")
  file(MAKE_DIRECTORY "${dir}/save")
  file(WRITE "${dir}/save/settings.ini" "[graphics]\nwindow_width = 1280\nwindow_height = 720\n${settings}")
  execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 FZGX_STALL_PER_MINUTE=${per_minute} ${env}
                          "FZGX_TEST_STALL=${stalls}"
                          "${EXE}" --save "${dir}/save" --data "$ENV{FZGX_DATA}" --null-audio --frames ${frames}
                          --input "${input}"
                  TIMEOUT ${run_timeout}
                  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err ENCODING UTF8)
  if(out MATCHES "stall catcher: not on this system yet")
    message("stall catcher test skipped: the stall catcher is not on this system yet")
    set(${out_var} "" PARENT_SCOPE)
    return()
  endif()
  if(NOT rc EQUAL 0 OR err MATCHES "PANIC|not decompiled yet|\\[vulkan error\\]")
    message(FATAL_ERROR "stall catcher (${name}): the run failed (exit ${rc}):\n${out}\n${err}")
  endif()
  file(GLOB logs "${dir}/save/logs/ProjectZero-*.log")
  list(LENGTH logs nlogs)
  if(NOT nlogs EQUAL 1)
    message(FATAL_ERROR "stall catcher (${name}): expected one session log in ${dir}/save/logs, found ${nlogs}")
  endif()
  file(READ "${logs}" log)
  set(${out_var} "${log}" PARENT_SCOPE)
endfunction()

function(expect name log)
  foreach(re IN LISTS ARGN)
    if(NOT log MATCHES "${re}")
      message(FATAL_ERROR "stall catcher (${name}): the session log has no line matching: ${re}\n${log}")
    endif()
  endforeach()
endfunction()

# Every full or short stall line (not a loading line, not a "not examined" one) says whether the game thread waits or
# computes.
function(expect_labels name log)
  string(REPLACE ";" "<semicolon>" log "${log}")  # (a CMake list's separator)
  string(REGEX MATCHALL "stall: [0-9]+ ms without a game picture[^\n]*" lines "${log}")
  foreach(line IN LISTS lines)
    if(line MATCHES ", loading\\):" OR line MATCHES ": not examined$")
      continue()
    endif()
    if(NOT line MATCHES "<semicolon> its CPU time [0-9]+ ms of [0-9]+ \\((it waits|it computes)\\)")
      message(FATAL_ERROR "stall catcher (${name}): a stall line without its waits / computes label:\n${line}")
    endif()
  endforeach()
endfunction()

# run 1: five kinds of stalls and the game's own loading pause, other programs named
stall_run(named "[diagnostics]\nname_other_programs = 1\n" 520 100 ""
          "600@200:test stall marker (open, seek, read);600@260;400@290:idle;600@320:baton;600@360:minimized;200@400:slow-read-in-loading"
          log)
if(log STREQUAL "")
  return()
endif()
expect(named "${log}"
       "stall catcher: looks at the game thread when no game picture came for 150 ms and 300 ms[^\n]*other programs named"
       "render: swapchain made \\(for the window\\)"
       "stall test: the game thread stops for 600 ms at frame 200"
       "stall: [0-9]+ ms without a game picture \\(after frame 200,[^\n]*the game thread is in test stall marker \\(open, seek, read\\) for [0-9]+ ms; its CPU time [0-9]+ ms of [0-9]+ \\(it waits\\)"
       "stall test: the game thread stops for 600 ms at frame 260"
       "stall: [0-9]+ ms without a game picture[^\n]*\\(after frame 260,[^\n]*\\(it computes\\) \\| stack: [^\n]*fzgx_test_stall_busy"
       "stall test: the game thread stops for 600 ms at frame 320 \\(waiting for the baton"
       "stall: [0-9]+ ms without a game picture \\(after frame 320,[^\n]*the game thread is in game baton wait \\(another game context runs game code\\) for [0-9]+ ms[^\n]* \\| baton holder: test baton holder \\(game context priority 0\\): in test baton holder \\(keeps the baton, asleep\\) for [0-9]+ ms, stack: [^\n]*KERNELBASE!SleepEx"
       "stall test: the game thread stops for 600 ms at frame 360"
       "stall test: the game thread stops for 400 ms at frame 290 \\(at its next wait for the display"
       "stall: [0-9]+ ms without a game picture \\(after frame (29[0-9]|3[01][0-9]), scene [A-Z_]+ / [A-Z_]+\\): the game thread is in no marked call; its CPU time [0-9]+ ms of [0-9]+ \\(it waits\\) \\| stack: [^\n]*fzgx_test_idle_freeze[^\n]* \\| page faults \\+[0-9]+ \\| system CPU [0-9]+ % \\| idle [0-9]+ % of it, [0-9]+ of about [0-9]+ display retraces came \\(not a loading pause: the retraces stopped\\)"
       "stall: [0-9]+ ms without a game picture \\(after frame 360,[^\n]*\\) \\(the window is minimized\\): the game thread is in test stall while minimized for [0-9]+ ms"
       "stall: [0-9]+ ms without a game picture \\(after frame [0-9]+, scene MD_TITLE / SMD_TITLE_MEMCARD, loading\\): the game's own pause - it waited for the display without drawing \\(idle [0-9]+ % of it, [0-9]+ of about [0-9]+ display retraces; its CPU time [0-9]+ ms of [0-9]+ \\(it (waits|computes)\\)\\) \\| page faults \\+[0-9]+ \\| system CPU [0-9]+ %"
       "stall test: the game's next disc read is held for 200 ms from the first look at a loading pause"
       "stall test: the game's disc read \\(thread [0-9]+\\) was held still for 200 ms"
       "stall: [0-9]+ ms without a game picture \\(after frame [0-9]+, scene MD_TITLE / SMD_TITLE_MEMCARD, loading\\): [^\n]* \\| disc reads at least (1[0-9][0-9]|[2-9][0-9][0-9]|[0-9][0-9][0-9][0-9]+) ms of it \\(no display retrace runs during a read\\)"
       "stall: [^\n]* \\| other programs: ")
if(log MATCHES "after frame (29[0-9]|3[01][0-9])[^\n]*, loading\\)")
  message(FATAL_ERROR "stall catcher (named): the idle freeze without retraces was taken for a loading pause:\n${log}")
endif()
if(log MATCHES "then the retraces stopped")
  message(FATAL_ERROR "stall catcher (named): the loading pause with a slow disc read was taken for a freeze:\n${log}")
endif()
expect_labels(named "${log}")
if(log MATCHES ": not examined|\\| short line \\(")
  message(FATAL_ERROR "stall catcher (named): a stall was not examined or got only a short line:\n${log}")
endif()

# run 2: the player's privacy setting off - the system's CPU use only; one full look a minute - short lines
stall_run(unnamed "[diagnostics]\nname_other_programs = 0\n" 520 1 FZGX_STALL_LOADING_PER_MINUTE=0
          "1@150:clock-back;600@200:test stall marker;600@230;600@260:test stall marker;400@300:idle-all;400@400:suspend-in-loading"
          log)
expect(unnamed "${log}"
       "stall catcher: looks at the game thread [^\n]*other programs not named \\(only the system's CPU use\\)"
       "stall test: from frame 150 the catcher reads the system's clock 1 day early"
       "stall: [0-9]+ ms without a game picture \\(after frame 200,[^\n]*the game thread is in test stall marker for [0-9]+ ms; its CPU time [0-9]+ ms of [0-9]+ \\(it waits\\) \\| stack: [^\n]*(ntdll|KERNELBASE)![^\n]* \\| system CPU [0-9]+ %"
       "stall: [0-9]+ ms without a game picture \\(after frame 230,[^\n]*\\(it computes\\)"
       "stall: [0-9]+ ms without a game picture \\(after frame 260,[^\n]*the game thread is in test stall marker for "
       "stall: [0-9]+ ms without a game picture \\(after frame (200|230|260),[^\n]* \\| short line \\(1 full looks outside races in the last minute\\)"
       "stall: [^\n]* \\| stack: [^\n]*(ntdll|KERNELBASE)!"
       "stall test: the game thread stops for 400 ms at frame 300 \\(at its next wait for the display[^\n]*the catcher's own thread stands still as long\\)"
       "stall: [0-9]+ ms without a game picture[^\n]*\\(after frame 3[0-4][0-9],[^\n]*\\| system CPU [0-9]+ % \\| idle [0-9]+ % of it, [0-9]+ of about [0-9]+ display retraces came \\(not a loading pause: the retraces stopped\\) \\| the catcher's own thread did not run for [0-9]+ ms of it \\(it got no processor: the whole program or the PC stood still, or other work kept every processor busy\\)")
if(log MATCHES "after frame 3[0-4][0-9][^\n]*, loading\\)")
  message(FATAL_ERROR "stall catcher (unnamed): the whole program standing still was taken for a loading pause:\n${log}")
endif()
# the name entry's loading pause, over the loading lines' limit (none listed in this run), that turned into a freeze
expect(unnamed "${log}"
       "stall test: the game thread is suspended for 400 ms from the first look at a loading pause"
       "stall test: the game thread \\(thread [0-9]+\\) was held still for 400 ms"
       "stall: [0-9]+ ms without a game picture \\(after frame [0-9]+, scene MD_TITLE / SMD_TITLE_MEMCARD\\): [^\n]* \\| idle [0-9]+ % of it, [0-9]+ of about [0-9]+ display retraces came \\(a loading pause at the first look after [0-9]+ ms: idle [0-9]+ %, [0-9]+ of about [0-9]+ retraces; then the retraces stopped: [0-9]+ of about [0-9]+ since[^)\n]*\\)")
if(log MATCHES ", loading\\): the game's own pause")
  message(FATAL_ERROR "stall catcher (unnamed): a loading line although FZGX_STALL_LOADING_PER_MINUTE=0:\n${log}")
endif()
expect_labels(unnamed "${log}")
if(log MATCHES "other programs: ")
  message(FATAL_ERROR "stall catcher (unnamed): a stall line names other programs although the setting is off:\n${log}")
endif()

# run 3: the program ends during a stall, and the watchdog thread is stuck on its way out (a run that hangs would be
# stopped by the time limit, and its exit code would not be 0)
set(run_timeout 45)
stall_run(ending "" 130 4 "" "400@130;60000@100:end-hang" log)
expect(ending "${log}"
       "stall test: at the end of the program the watchdog thread will stay in its last flush for 60000 ms"
       "stall: [0-9]+ ms without a game picture \\(after frame 130,[^\n]*\\(it computes\\) \\| stack: [^\n]*\\| the program ended before the next picture"
       "stall test: the watchdog thread stays in its last flush for 60000 ms"
       "watchdog: its thread did not end within 1 s at the end of the program: left to the system")
# (stacks are named at the end only when a stack was named earlier in the run: none of the boot's stalls is a full
# look on an idle PC, but a busy PC may give one)
string(FIND "${log}" "stall test: the game thread stops for 400 ms at frame 130" at)
string(SUBSTRING "${log}" 0 ${at} before)
if(NOT before MATCHES "\\| stack: ")
  expect(ending "${log}"
         "after frame 130,[^\n]*\\| stack: [^\n]*ProjectZero\\+0x[0-9a-f]+[^\n]* \\(module\\+offset only: the program ended before any stack was named\\)")
endif()
message("stall catcher: every stall has its line (full, short, loading); the privacy setting removes the other programs; "
        "the program ends although the watchdog thread is stuck")
