# The session log's frame-rate line and the deliberate waits left out of the stall and slow-frame lines
# (docs/DIAGNOSTICS.md; ctest app_diag_lines, about 15 s):
#   cmake -DEXE=<ProjectZero> -DOUT=<folder> -P check_diag_lines.cmake
# Needs FZGX_DATA (skipped without); Windows only (the stall catcher: elsewhere it says it is not there yet: skipped).
# One real-time run from the boot (tests/app/diag_lines.txt: the memory card prompt answered at frame 400, the in-game
# menu opened at frame 500) in a window that is never shown (FZGX_HIDDEN_WINDOW=1, --null-audio, a 1280x720 window from
# settings.ini), --frames 560, with FZGX_MENU_TEST=close:120 (each visit of the in-game menu ends after 120 of its frames,
# about 1 s) and the development switch FZGX_TEST_STALL:
#   "25@220-380": the game thread computes 25 ms more at every frame from 220 to 380 (about 30 game frames a second
#     instead of 60 for about 5 s): exactly one line "frame rate: the game ran at N game frames a second for N s (frames
#     A-B, ..." with N from 10 to 49 and A, B within 40 frames of 220 and 380 - a game slower than the console while it
#     was working (the game's own slow scenes, which wait for the display most of the time, give none);
#   "1@400:menu-in-loading": at the stall catcher's first look at the next loading pause (the name entry's, about frame
#     463) the in-game menu is asked to open, as if the player pressed its key during the pause: the menu's time (about
#     1 s, a deliberate wait: the game is paused) is left out of that pause's loading line - it says "| and N ms of a
#     deliberate wait left out (...)", the game idle 50 % of it or more, and not "the retraces stopped during it"
#     (0.9.0 counted the menu in: idle about 20 %, the retraces stopped).
# The in-game menu at frame 500 (and the one in the loading pause) give no slow-frame line of 900 ms or more: the time
# from one game frame to the next leaves the menu out. Both menu visits are logged ("menu: open (the game is paused)",
# "menu: closed (back to the game)" twice) and the run ends with exit code 0.
if(NOT DEFINED ENV{FZGX_DATA} OR "$ENV{FZGX_DATA}" STREQUAL "")
  message("diag lines test skipped: FZGX_DATA not set")
  return()
endif()
set(dir "${OUT}")
file(REMOVE_RECURSE "${dir}")
file(MAKE_DIRECTORY "${dir}/save")
file(WRITE "${dir}/save/settings.ini" "[graphics]\nwindow_width = 1280\nwindow_height = 720\n")
execute_process(COMMAND ${CMAKE_COMMAND} -E env FZGX_HIDDEN_WINDOW=1 FZGX_MENU_TEST=close:120
                        "FZGX_TEST_STALL=25@220-380;1@400:menu-in-loading"
                        "${EXE}" --save "${dir}/save" --data "$ENV{FZGX_DATA}" --null-audio --frames 560
                        --input "${CMAKE_CURRENT_LIST_DIR}/diag_lines.txt"
                TIMEOUT 150
                RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err ENCODING UTF8)
if(out MATCHES "stall catcher: not on this system yet")
  message("diag lines test skipped: the stall catcher is not on this system yet")
  return()
endif()
if(NOT rc EQUAL 0 OR err MATCHES "PANIC|not decompiled yet|\\[vulkan error\\]")
  message(FATAL_ERROR "diag lines: the run failed (exit ${rc}):\n${out}\n${err}")
endif()
file(GLOB logs "${dir}/save/logs/ProjectZero-*.log")
list(LENGTH logs nlogs)
if(NOT nlogs EQUAL 1)
  message(FATAL_ERROR "diag lines: expected one session log in ${dir}/save/logs, found ${nlogs}")
endif()
file(READ "${logs}" log)
string(REPLACE "\r" "" log "${log}")            # (the log's lines end with CR LF)
string(REPLACE ";" "<semicolon>" log "${log}")  # (a CMake list's separator)

function(expect_count what re count)
  string(REGEX MATCHALL "${re}" found "${log}")
  list(LENGTH found n)
  if(NOT n EQUAL count)
    message(FATAL_ERROR "diag lines: ${what}: ${n} line(s) matching\n  ${re}\nexpected ${count}:\n${log}")
  endif()
endfunction()

# the development switch's own lines (one for the range)
expect_count("the range's stall test line"
             "stall test: the game thread stops for 25 ms at every frame from 220 to 380 \\(busy in fzgx_test_stall_busy\\)"
             1)
expect_count("the range's per-frame stall test lines" "stall test: the game thread stops for 25 ms at frame" 0)
expect_count("the menu-in-loading switch armed"
             "stall test: the in-game menu will be asked to open at the next loading pause's first look \\(armed at frame 400\\)"
             1)
expect_count("the menu asked to open in the loading pause"
             "stall test: the in-game menu is asked to open at the first look at a loading pause" 1)
expect_count("no menu to open" "stall test: the in-game menu is asked to open[^\n]*\\(no menu in this run\\)" 0)

# (1) the frame-rate line of the slowed frames 220-380, and only that one there
string(REGEX MATCHALL "frame rate: the game ran at [^\n]*" rate_lines "${log}")
set(in_range 0)
foreach(line IN LISTS rate_lines)
  if(line MATCHES "^frame rate: the game ran at [0-9.]+ game frames a second for [0-9.]+ s \\(frames ([0-9]+)-([0-9]+),")
    if(CMAKE_MATCH_1 GREATER_EQUAL 180 AND CMAKE_MATCH_1 LESS_EQUAL 420)
      math(EXPR in_range "${in_range} + 1")
    endif()
  else()
    message(FATAL_ERROR "diag lines: a frame-rate line of another shape:\n${line}")
  endif()
endforeach()
if(NOT in_range EQUAL 1)
  message(FATAL_ERROR "diag lines: ${in_range} frame-rate lines start within frames 180-420, expected exactly one:\n${log}")
endif()
expect_count("the frame-rate line of frames 220-380"
             "frame rate: the game ran at ([1-4][0-9])\\.[0-9] game frames a second for [0-9]+\\.[0-9] s \\(frames (1[89][0-9]|2[0-5][0-9]|260)-(3[4-9][0-9]|4[01][0-9]|420), scene [^\n]*\\): slower than the console's 59\\.94 - its frames took longer to make than a display retrace \\(game and renderer [0-9]+\\.[0-9] ms a frame, waiting [0-9]+\\.[0-9] ms, the longest frame [0-9]+ ms\\)"
             1)
list(LENGTH rate_lines nrate)
if(nrate GREATER 1)
  message("diag lines: note: ${nrate} frame-rate lines in all (the others outside frames 180-420)")
endif()

# (2) the name entry's loading pause with the in-game menu in it: the menu's time left out
string(REGEX MATCHALL "stall: [0-9]+ ms without a game picture \\(after frame [0-9]+, scene MD_TITLE / SMD_TITLE_MEMCARD, loading\\)[^\n]*deliberate wait left out[^\n]*"
       waited "${log}")
list(LENGTH waited nwaited)
if(NOT nwaited EQUAL 1)
  message(FATAL_ERROR "diag lines: ${nwaited} loading lines with a deliberate wait left out, expected one:\n${log}")
endif()
if(NOT waited MATCHES "the game's own pause - it waited for the display without drawing \\(idle ([5-9][0-9]|100) % of it, [0-9]+ of about [0-9]+ display retraces")
  message(FATAL_ERROR "diag lines: the loading line with the menu in it: the game not idle half of the time or more:\n${waited}")
endif()
if(NOT waited MATCHES " \\| and [0-9]+ ms of a deliberate wait left out \\(the in-game menu, the window not in front with Pause, or a message box: the game was paused\\)$")
  message(FATAL_ERROR "diag lines: the loading line with the menu in it does not end with the wait left out:\n${waited}")
endif()
if(waited MATCHES "the retraces stopped during it")
  message(FATAL_ERROR "diag lines: the loading line with the menu in it says the retraces stopped:\n${waited}")
endif()

# (3) no slow frame of 900 ms or more (the menus' time is left out)
expect_count("slow-frame lines of 900 ms or more" "slow frame: ([0-9][0-9][0-9][0-9]+|9[0-9][0-9])\\." 0)

# (4) both menu visits
expect_count("menu openings" "menu: open \\(the game is paused\\)" 2)
expect_count("menu closings" "menu: closed \\(back to the game\\)" 2)
message("diag lines: the frame-rate line of the slowed frames, the menu's time left out of the loading pause's line and "
        "of the slow-frame lines")
